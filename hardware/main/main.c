#include "sdkconfig.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "message_sync.h"
#include "note.h"
#include "wifi_setup.h"
#include "button.h"
#include "esp_timer.h"
#include <stdio.h>

#define MENU GPIO_NUM_2
#define BERRY CONFIG_E_PAPER_NOTE_BUTTON
#define MESSAGE_INTERVAL_US (60LL*60*1000000)
static TaskHandle_t display_owner;
static uint8_t frame[FRAME_BYTES];

enum { UI_NEXT=1, UI_WIFI=2, UI_MESSAGES=4, UI_HOURLY=8 };

static void hourly_message(void *unused)
{
    xTaskNotify(display_owner,UI_HOURLY,eSetBits);
}

static void messages_changed(void)
{
    xTaskNotify(display_owner,UI_MESSAGES,eSetBits);
}

static void wifi_changed(void)
{
    xTaskNotify(display_owner,UI_WIFI,eSetBits);
}

static void buttons(void *unused)
{
    button_state_t state={0};
    for (;;) {
        bool down=!gpio_get_level(MENU) || !gpio_get_level(BERRY);
        button_event_t action=button_update(&state,down,esp_timer_get_time()/1000);
        if (action==BUTTON_LONG) wifi_setup_request();
        else if (action==BUTTON_SHORT) {
            xTaskNotify(display_owner,UI_NEXT,eSetBits);
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

void app_main(void)
{
    gpio_config_t inputs = {
        .pin_bit_mask = (1ULL << MENU) | (1ULL << BERRY),
        .mode = GPIO_MODE_INPUT, .pull_up_en = GPIO_PULLUP_ENABLE
    };
    ESP_ERROR_CHECK(gpio_config(&inputs));
    if (!panel_start()) return;
    display_owner = xTaskGetCurrentTaskHandle();
    esp_timer_handle_t message_timer;
    const esp_timer_create_args_t timer_args = {
        .callback=hourly_message, .name="hourly_message"
    };
    ESP_ERROR_CHECK(esp_timer_create(&timer_args,&message_timer));
    ESP_ERROR_CHECK(esp_timer_start_periodic(message_timer,MESSAGE_INTERVAL_US));
    esp_err_t sync_err=message_sync_start(messages_changed);
    if (sync_err!=ESP_OK) ESP_LOGE("e-paper-note", "Message task: %s", esp_err_to_name(sync_err));
    if (xTaskCreate(buttons, "buttons", 3072, NULL, 3, NULL) != pdPASS) {
        ESP_LOGE("e-paper-note", "Button task allocation failed");
        return;
    }
    ESP_LOGI("e-paper-note", "MENU or GPIO %d to GND advances the note", BERRY);
    esp_err_t wifi_err=wifi_setup_start(wifi_changed);
    if (wifi_err!=ESP_OK) ESP_LOGE("e-paper-note", "Wi-Fi task: %s", esp_err_to_name(wifi_err));
    bool flip = false;
#ifdef CONFIG_E_PAPER_NOTE_FLIP
    flip = true;
#endif
    bool advance=false;
    bool show_setup=false;
    for (;;) {
        wifi_setup_status_t status;
        wifi_setup_status(&status);
        if (show_setup && status.setup) {
            char instructions[128];
            snprintf(instructions,sizeof instructions,"Wi-Fi setup\n%s\nPW: %s\n192.168.4.1",status.ssid,status.password);
            if (!render(frame,instructions,flip)) render(frame,"Wi-Fi setup error",flip);
        } else {
            char text[MESSAGE_LENGTH+1],author[MESSAGE_AUTHOR_LENGTH+1],date[11];
            message_sync_current(text,author,date,advance);
            if (!render_quote(frame,text,author,date,flip)) render(frame,"Check message length",flip);
        }
        if (!panel_show(frame)) {
            ESP_LOGE("e-paper-note", "Panel refresh failed; Wi-Fi remains available");
            vTaskSuspend(NULL);
        }
        ESP_LOGI("e-paper-note", "Display ready");
        uint32_t events;
        xTaskNotifyWait(0,UINT32_MAX,&events,portMAX_DELAY);
        advance=(events & (UI_NEXT|UI_HOURLY))!=0;
        if (events & UI_WIFI) show_setup=true;
        else if (events & UI_NEXT) show_setup=false;
    }
}

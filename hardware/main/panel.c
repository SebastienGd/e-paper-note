#include "sdkconfig.h"
#include "note.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>

enum { POWER=7, BUSY=9, RESET=10, MOSI=11, CLK=12, DC=13, CS=14 };
static spi_device_handle_t spi;
static bool jd;
static uint8_t data[FRAME_BYTES] __attribute__((aligned(4)));

static void delay_ms(unsigned ms) { vTaskDelay(pdMS_TO_TICKS(ms) + 1); }

static void send_bytes(bool payload, const uint8_t *src, size_t n)
{
    ESP_ERROR_CHECK(gpio_set_level(DC, payload));
    spi_transaction_t tx = { .length = n * 8, .tx_buffer = src };
    ESP_ERROR_CHECK(spi_device_transmit(spi, &tx));
}

static void cmd(uint8_t reg) { send_bytes(false, &reg, 1); }
#define SET(reg, ...) do { const uint8_t args[] = {__VA_ARGS__}; \
    cmd(reg); send_bytes(true, args, sizeof args); } while (0)

static bool ready(bool refresh)
{
    delay_ms(20);
    int64_t deadline = esp_timer_get_time() + 15000000;
    bool seen = false;
    while (gpio_get_level(BUSY) != (int)jd) {
        seen = true;
        if (esp_timer_get_time() >= deadline) {
            ESP_LOGE("panel", "BUSY timeout. Check controller in menuconfig > e-paper-note");
            return false;
        }
        delay_ms(10);
    }
    if (refresh && !seen) {
        ESP_LOGE("panel", "No refresh pulse. Verify controller selection and panel power");
        return false;
    }
    return true;
}

static void reset_panel(void)
{
    gpio_set_level(RESET, 0);
    delay_ms(100);
    gpio_set_level(RESET, 1);
    delay_ms(250);
}

bool panel_start(void)
{
    gpio_config_t outputs = {
        .pin_bit_mask=(1ULL<<POWER)|(1ULL<<DC)|(1ULL<<RESET),
        .mode=GPIO_MODE_OUTPUT
    };
    ESP_ERROR_CHECK(gpio_config(&outputs));
    ESP_ERROR_CHECK(gpio_set_direction(BUSY, GPIO_MODE_INPUT));
    gpio_set_level(RESET, 1);
    gpio_set_level(POWER, 1);
    delay_ms(150);
    spi_bus_config_t bus = {
        .mosi_io_num=MOSI, .miso_io_num=-1, .sclk_io_num=CLK,
        .quadwp_io_num=-1, .quadhd_io_num=-1, .max_transfer_sz=FRAME_BYTES
    };
    spi_device_interface_config_t dev = {
        .clock_speed_hz=2000000, .mode=0, .spics_io_num=CS, .queue_size=1
    };
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO));
    ESP_ERROR_CHECK(spi_bus_add_device(SPI2_HOST, &dev, &spi));
    reset_panel();
#if defined(CONFIG_E_PAPER_NOTE_AUTO)
    jd = gpio_get_level(BUSY);
    delay_ms(100);
    if (gpio_get_level(BUSY) != (int)jd) {
        ESP_LOGE("panel", "Unstable BUSY. Select controller manually");
        return false;
    }
#elif defined(CONFIG_E_PAPER_NOTE_JD)
    jd = true;
#else
    jd = false;
#endif
    ESP_LOGI("panel", "Using %s", jd ? "JD79661" : "SSD1680");
    return ready(false);
}

static void address_zero(void) { SET(0x4e,0); SET(0x4f,0,0); }

static void prepare_frame(const uint8_t *frame, bool invert)
{
    // Apply the panel's polarity correction after controller-specific encoding.
    // The renderer continues to use 1 for ink and 0 for the background.
#ifdef CONFIG_E_PAPER_NOTE_INVERT
    invert = !invert;
#endif
    for (size_t i=0; i<sizeof data; ++i)
        data[i] = invert ? (uint8_t)~frame[i] : frame[i];
}

static bool show_ssd(const uint8_t *frame)
{
    cmd(0x12);
    if (!ready(false)) return false;
    SET(0x01,249,0,0);
    SET(0x11,3);
    SET(0x44,0,15);
    SET(0x45,0,0,249,0);
    SET(0x3c,1);
    SET(0x18,0x80);
    address_zero();
    memset(data, 0xff, sizeof data);
    cmd(0x26);
    send_bytes(true, data, sizeof data);
    address_zero();
    prepare_frame(frame,true);
    cmd(0x24);
    send_bytes(true, data, sizeof data);
    SET(0x22,0xf7);
    cmd(0x20);
    if (!ready(true)) return false;
    SET(0x10,1);
    return true;
}

// Full-refresh parameters from Elecrow's arduino-v1.2 example.
// Each waveform consists of one active phase followed by zero padding.
static void waveform(bool alternate)
{
    const uint8_t phases[] = {0,0x60,0x20,0x10,0x90};
    uint8_t lut[56] = {1,0,20,20,1,0,0,1};
    for (unsigned i=0; i<5; i++) {
        lut[1] = phases[alternate && (i==2 || i==3) ? 5-i : i];
        cmd(0x20+i);
        send_bytes(true, lut, sizeof lut);
    }
}

static bool show_jd(const uint8_t *frame)
{
    SET(0,0xf7,0x8a);
    SET(1,3,0,0x3f,0x3f,3);
    SET(3,0);
    SET(6,0x27,0x27,0x2f);
    SET(0x30,0x0d);
    SET(0x60,0x22);
    SET(0x82,7);
    SET(0xe3,0x88);
    SET(0x41,0);
    SET(0x61,128,0,250);
    SET(0x65,0,0,0);
    SET(0x50,0xb7);
    memset(data, 0xff, sizeof data);
    cmd(0x10); send_bytes(true,data,sizeof data);
    cmd(0x13); send_bytes(true,data,sizeof data);
    waveform(false);
    SET(0x17,0xa5);
    if (!ready(true)) return false;
    SET(0x50,0xd7);
    prepare_frame(frame,false);
    cmd(0x13); send_bytes(true,data,sizeof data);
    waveform(true);
    SET(0x17,0xa5);
    if (!ready(true)) return false;
    SET(7,0xa5);
    return true;
}

bool panel_show(const uint8_t *frame)
{
    reset_panel();
    if (!ready(false)) return false;
    bool ok = jd ? show_jd(frame) : show_ssd(frame);
    delay_ms(100);
    return ok;
}

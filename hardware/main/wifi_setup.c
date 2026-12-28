#include "wifi_setup.h"
#include "setup_portal.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/event_groups.h"
#include <stdio.h>
#include <string.h>

#define LINK_UP BIT0
#define LINK_DOWN BIT1
#define LINK_ATTEMPT BIT2
#define OPEN_SETUP BIT0
#define SECOND 1000000LL
#define SETUP_LIFETIME (240*SECOND)
#define TRY_TIME (30*SECOND)
static const char *TAG="e-paper-note_wifi";
static TaskHandle_t worker;
static QueueHandle_t submissions;
static EventGroupHandle_t link_events;
static portMUX_TYPE lock=portMUX_INITIALIZER_UNLOCKED;
static wifi_setup_status_t state;
static bool submitting;
static void (*ui_changed)(void);
static esp_netif_t *ap_netif;
typedef struct { wifi_credentials_t credentials; char token[33]; } submission_t;

void wifi_setup_status(wifi_setup_status_t *out)
{
    portENTER_CRITICAL(&lock);
    *out=state;
    portEXIT_CRITICAL(&lock);
}

static void message(const char *text)
{
    portENTER_CRITICAL(&lock);
    snprintf(state.message,sizeof state.message,"%s",text);
    portEXIT_CRITICAL(&lock);
}

static void release_submission(void)
{
    portENTER_CRITICAL(&lock);
    submitting=false;
    portEXIT_CRITICAL(&lock);
}

static bool submit(const wifi_credentials_t *credentials, const char *token)
{
    portENTER_CRITICAL(&lock);
    bool accept=state.setup && !submitting && !strcmp(token,state.token);
    if (accept) submitting=true;
    portEXIT_CRITICAL(&lock);
    if (!accept) return false;
    submission_t item={.credentials=*credentials};
    memcpy(item.token,token,sizeof item.token);
    bool queued=xQueueSend(submissions,&item,0)==pdTRUE;
    memset(&item,0,sizeof item);
    if (!queued) release_submission();
    return queued;
}

static void events(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base==IP_EVENT && id==IP_EVENT_STA_GOT_IP) {
        xEventGroupSetBits(link_events,LINK_UP);
    } else if (base==WIFI_EVENT && id==WIFI_EVENT_STA_DISCONNECTED) {
        xEventGroupClearBits(link_events,LINK_UP|LINK_ATTEMPT);
        xEventGroupSetBits(link_events,LINK_DOWN);
    } else if (base==IP_EVENT && id==IP_EVENT_STA_LOST_IP) {
        xEventGroupClearBits(link_events,LINK_UP);
    }
}

static esp_err_t load_credentials(wifi_credentials_t *out)
{
    nvs_handle_t handle;
    esp_err_t err=nvs_open("epaper_wifi",NVS_READONLY,&handle);
    if (err!=ESP_OK) return err;
    size_t size=sizeof *out;
    err=nvs_get_blob(handle,"credentials",out,&size);
    nvs_close(handle);
    if (err==ESP_OK && (size!=sizeof *out || !out->ssid[0] ||
        !memchr(out->ssid,0,sizeof out->ssid) || !memchr(out->password,0,sizeof out->password)))
        err=ESP_ERR_INVALID_SIZE;
    return err;
}

static esp_err_t save_credentials(const wifi_credentials_t *credentials)
{
    nvs_handle_t handle;
    esp_err_t err=nvs_open("epaper_wifi",NVS_READWRITE,&handle);
    if (err!=ESP_OK) return err;
    err=nvs_set_blob(handle,"credentials",credentials,sizeof *credentials);
    if (err==ESP_OK) err=nvs_commit(handle);
    nvs_close(handle);
    return err;
}

static esp_err_t disconnect(void)
{
    if (!(xEventGroupGetBits(link_events)&(LINK_UP|LINK_ATTEMPT))) return ESP_OK;
    xEventGroupClearBits(link_events,LINK_DOWN);
    esp_err_t err=esp_wifi_disconnect();
    if (err==ESP_OK && !(xEventGroupWaitBits(link_events,LINK_DOWN,pdTRUE,pdTRUE,
                                           pdMS_TO_TICKS(2000))&LINK_DOWN))
        return ESP_ERR_TIMEOUT;
    if (err!=ESP_OK && err!=ESP_ERR_WIFI_NOT_CONNECT) return err;
    xEventGroupClearBits(link_events,LINK_UP|LINK_ATTEMPT);
    return ESP_OK;
}

static esp_err_t connect_to(const wifi_credentials_t *credentials)
{
    esp_err_t err=disconnect();
    if (err!=ESP_OK) return err;
    wifi_config_t config={0};
    memcpy(config.sta.ssid,credentials->ssid,strlen(credentials->ssid));
    memcpy(config.sta.password,credentials->password,strlen(credentials->password));
    config.sta.threshold.authmode=credentials->password[0]?WIFI_AUTH_WPA2_PSK:WIFI_AUTH_OPEN;
    config.sta.pmf_cfg.capable=true;
    err=esp_wifi_set_config(WIFI_IF_STA,&config);
    memset(&config,0,sizeof config);
    if (err==ESP_OK) {
        xEventGroupSetBits(link_events,LINK_ATTEMPT);
        err=esp_wifi_connect();
        if (err!=ESP_OK) xEventGroupClearBits(link_events,LINK_ATTEMPT);
    }
    return err;
}

static esp_err_t open_setup(void)
{
    wifi_setup_status_t next={.setup=true};
    uint8_t mac[6],random[16];
    esp_read_mac(mac,ESP_MAC_WIFI_SOFTAP);
    snprintf(next.ssid,sizeof next.ssid,"e-paper-note-%02X%02X%02X",mac[3],mac[4],mac[5]);
    esp_fill_random(random,sizeof random);
    for (unsigned i=0;i<6;i++) snprintf(next.password+2*i,3,"%02x",random[i]);
    esp_fill_random(random,sizeof random);
    for (unsigned i=0;i<16;i++) snprintf(next.token+2*i,3,"%02x",random[i]);
    strcpy(next.message,"Enter your home Wi-Fi details. Setup closes after four minutes.");
    wifi_config_t config={0};
    strcpy((char *)config.ap.ssid,next.ssid);
    strcpy((char *)config.ap.password,next.password);
    config.ap.ssid_len=strlen(next.ssid);
    config.ap.channel=1;
    config.ap.max_connection=2;
    config.ap.authmode=WIFI_AUTH_WPA2_PSK;
    esp_err_t err=esp_wifi_set_mode(WIFI_MODE_APSTA);
    if (err==ESP_OK) err=esp_wifi_set_config(WIFI_IF_AP,&config);
    memset(&config,0,sizeof config);
    if (err==ESP_OK) err=setup_portal_start(submit);
    if (err!=ESP_OK) {
        esp_wifi_set_mode(WIFI_MODE_STA);
        return err;
    }
    portENTER_CRITICAL(&lock);
    next.connected=state.connected;
    state=next;
    submitting=false;
    portEXIT_CRITICAL(&lock);
    if (ui_changed) ui_changed();
    ESP_LOGI(TAG,"Setup hotspot opened for four minutes");
    return ESP_OK;
}

static void close_setup(void)
{
    portENTER_CRITICAL(&lock);
    state.setup=false;
    memset(state.password,0,sizeof state.password);
    memset(state.token,0,sizeof state.token);
    submitting=false;
    portEXIT_CRITICAL(&lock);
    setup_portal_stop();
    esp_wifi_set_mode(WIFI_MODE_STA);
    if (ui_changed) ui_changed();
    ESP_LOGI(TAG,"Setup hotspot closed");
}

#define INIT(call) do { esp_err_t err=(call); if (err!=ESP_OK) { \
    ESP_LOGE(TAG,"%s failed: %s",#call,esp_err_to_name(err)); goto failed; } } while (0)

static void network_task(void *unused)
{
    // Never erase NVS automatically: it will also hold the future offline cache.
    INIT(nvs_flash_init());
    INIT(esp_netif_init());
    INIT(esp_event_loop_create_default());
    esp_netif_t *station=esp_netif_create_default_wifi_sta();
    ap_netif=esp_netif_create_default_wifi_ap();
    if (!station || !ap_netif) goto failed;
    INIT(esp_netif_set_hostname(station,"e-paper-note"));
    // Bind DNS to the AP only and advertise it explicitly to captive clients.
    INIT(esp_netif_dhcps_stop(ap_netif));
    esp_netif_ip_info_t ip;
    INIT(esp_netif_get_ip_info(ap_netif,&ip));
    esp_netif_dns_info_t dns={.ip.type=ESP_IPADDR_TYPE_V4,.ip.u_addr.ip4=ip.ip};
    INIT(esp_netif_set_dns_info(ap_netif,ESP_NETIF_DNS_MAIN,&dns));
    uint8_t offer=1;
    INIT(esp_netif_dhcps_option(ap_netif,ESP_NETIF_OP_SET,ESP_NETIF_DOMAIN_NAME_SERVER,&offer,sizeof offer));
    INIT(esp_netif_dhcps_start(ap_netif));
    wifi_init_config_t config=WIFI_INIT_CONFIG_DEFAULT();
    INIT(esp_wifi_init(&config));
    INIT(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    INIT(esp_event_handler_register(WIFI_EVENT,WIFI_EVENT_STA_DISCONNECTED,events,NULL));
    INIT(esp_event_handler_register(IP_EVENT,IP_EVENT_STA_GOT_IP,events,NULL));
    INIT(esp_event_handler_register(IP_EVENT,IP_EVENT_STA_LOST_IP,events,NULL));
    INIT(esp_wifi_set_mode(WIFI_MODE_STA));
    INIT(esp_wifi_start());

    wifi_credentials_t saved={0},candidate={0};
    esp_err_t loaded=load_credentials(&saved);
    bool have_saved=loaded==ESP_OK;
    if (!have_saved && loaded!=ESP_ERR_NVS_NOT_FOUND)
        ESP_LOGW(TAG,"Saved credentials unavailable: %s",esp_err_to_name(loaded));
    bool trial=false,was_connected=false;
    int64_t trial_end=0,setup_end=0,next_retry=0;
    unsigned retry_seconds=2;
    if (have_saved) {
        esp_err_t err=connect_to(&saved);
        ESP_LOGI(TAG,"Connecting to saved network (%s)",esp_err_to_name(err));
        next_retry=esp_timer_get_time()+TRY_TIME;
    } else if (open_setup()==ESP_OK) setup_end=esp_timer_get_time()+SETUP_LIFETIME;

    for (;;) {
        uint32_t notifications=0;
        xTaskNotifyWait(0,UINT32_MAX,&notifications,pdMS_TO_TICKS(250));
        int64_t now=esp_timer_get_time();
        wifi_setup_status_t current;
        wifi_setup_status(&current);
        if (notifications&OPEN_SETUP) {
            if (current.setup) { if (ui_changed) ui_changed(); }
            else if (open_setup()!=ESP_OK) ESP_LOGE(TAG,"Could not open setup hotspot");
            setup_end=now+SETUP_LIFETIME;
            wifi_setup_status(&current);
        }
        submission_t item;
        if (xQueueReceive(submissions,&item,0)==pdTRUE) {
            if (current.setup && !trial && !strcmp(item.token,current.token)) {
                candidate=item.credentials;
                message("Connecting to your network. This can take up to 30 seconds.");
                trial=true;
                trial_end=now+TRY_TIME;
                setup_end=now+SETUP_LIFETIME;
                if (connect_to(&candidate)!=ESP_OK) trial_end=now;
            } else release_submission();
            memset(&item,0,sizeof item);
        }
        bool connected=(xEventGroupGetBits(link_events)&LINK_UP)!=0;
        portENTER_CRITICAL(&lock);
        state.connected=connected;
        portEXIT_CRITICAL(&lock);
        if (connected && !was_connected) ESP_LOGI(TAG,"Wi-Fi connected; IP address acquired");
        if (!connected && was_connected) {
            ESP_LOGI(TAG,"Wi-Fi disconnected; messages remain available offline");
            next_retry=now+2*SECOND;
        }
        was_connected=connected;
        if (trial && connected) {
            esp_err_t err=save_credentials(&candidate);
            if (err==ESP_OK) {
                saved=candidate;
                have_saved=true;
                message("Wi-Fi saved. Upload your dashboard pairing file below. Setup stays open for four minutes.");
                // Wi-Fi is only the first setup step; keep HTTP/DNS available
                // so the user can upload the dashboard credential afterwards.
                setup_end=now+SETUP_LIFETIME;
                release_submission();
                ESP_LOGI(TAG,"New Wi-Fi credentials saved");
            } else {
                message("Connected, but saving failed. Please try again before unplugging.");
                ESP_LOGE(TAG,"Saving credentials failed: %s",esp_err_to_name(err));
                release_submission();
            }
            trial=false;
            memset(&candidate,0,sizeof candidate);
        } else if (trial && now>=trial_end) {
            trial=false;
            memset(&candidate,0,sizeof candidate);
            message("Could not connect. Check the password and use a 2.4 GHz network.");
            release_submission();
            if (have_saved) connect_to(&saved); else disconnect();
            next_retry=now+TRY_TIME;
        }
        if (connected) retry_seconds=2;
        if (!trial && !connected && have_saved && now>=next_retry) {
            esp_err_t err=connect_to(&saved);
            if (err!=ESP_OK) ESP_LOGW(TAG,"Reconnect attempt: %s",esp_err_to_name(err));
            next_retry=esp_timer_get_time()+TRY_TIME+retry_seconds*SECOND;
            retry_seconds=retry_seconds<30?retry_seconds*2:60;
        }
        if (current.setup && now>=setup_end) {
            close_setup();
        }
    }
failed:
    message("Wi-Fi unavailable. Messages still work; check the serial log.");
    ESP_LOGE(TAG,"Wi-Fi initialization failed; continuing offline");
    // Keep the task handle valid, even if initialization failed.
    for (;;) vTaskDelay(pdMS_TO_TICKS(1000));
}

esp_err_t wifi_setup_start(void (*changed)(void))
{
    if (worker) return ESP_ERR_INVALID_STATE;
    ui_changed=changed;
    submissions=xQueueCreate(1,sizeof(submission_t));
    link_events=xEventGroupCreate();
    if (!submissions || !link_events) return ESP_ERR_NO_MEM;
    message("Starting Wi-Fi...");
    if (xTaskCreate(network_task,"e-paper-note_wifi",6144,NULL,3,&worker)!=pdPASS)
        return ESP_ERR_NO_MEM;
    return ESP_OK;
}

void wifi_setup_request(void)
{
    if (worker) xTaskNotify(worker,OPEN_SETUP,eSetBits);
}

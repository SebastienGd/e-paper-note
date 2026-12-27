#include "message_sync.h"
#include "messages.h"
#include "wifi_setup.h"
#include "sync_policy.h"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_netif_sntp.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define SNAPSHOT_VERSION 2
#define FIVE_MINUTES (300LL*1000000)
#define RETRY_DELAY (5LL*1000000)
static const char *TAG="messages";
static SemaphoreHandle_t guard;
static QueueHandle_t pairings;
static message_batch_t library;
static char current[MESSAGE_LENGTH+1];
static message_sync_status_t status;
static void (*ui_changed)(void);
typedef struct { uint32_t version; message_pairing_t pairing; message_batch_t batch; } snapshot_t;
// Owned exclusively by the sync task, kept off its stack.
static snapshot_t snapshot,candidate;

static void report(const char *message,bool busy)
{
    xSemaphoreTake(guard,portMAX_DELAY);
    snprintf(status.message,sizeof status.message,"%s",message);
    status.busy=busy;
    xSemaphoreGive(guard);
}

void message_sync_status(message_sync_status_t *out)
{
    if (!guard) { *out=(message_sync_status_t){0}; return; }
    xSemaphoreTake(guard,portMAX_DELAY);
    *out=status;
    xSemaphoreGive(guard);
}

void message_sync_current(char out[MESSAGE_LENGTH+1],char author[MESSAGE_AUTHOR_LENGTH+1],char date[11],bool advance)
{
    author[0]=date[0]=0;
    if (!guard) { strcpy(out,"You feel like home."); return; }
    xSemaphoreTake(guard,portMAX_DELAY);
    if (!library.count) strcpy(current,"No active messages.");
    else if (advance || !current[0]) strcpy(current,library.text[message_choose(&library,current,esp_random())]);
    strcpy(out,current);
    for (unsigned i=0;i<library.count;i++) if (!strcmp(current,library.text[i])) {
        strcpy(author,library.author[i]);
        strcpy(date,library.date[i]);
        break;
    }
    xSemaphoreGive(guard);
}

static void publish(const message_batch_t *batch)
{
    xSemaphoreTake(guard,portMAX_DELAY);
    bool changed=memcmp(&library,batch,sizeof library)!=0;
    library=*batch;
    status.count=library.count;
    status.paired=true;
    bool present=false;
    for (unsigned i=0;i<library.count;i++) if (!strcmp(current,library.text[i])) present=true;
    if (!present) {
        if (library.count) strcpy(current,library.text[message_choose(&library,current,esp_random())]);
        else strcpy(current,"No active messages.");
    }
    xSemaphoreGive(guard);
    if (changed && ui_changed) ui_changed();
}

bool message_sync_pair(const char *json,size_t length)
{
    if (!pairings) return false;
    message_pairing_t pairing;
    if (!message_parse_pairing(json,length,&pairing)) return false;
    xSemaphoreTake(guard,portMAX_DELAY);
    bool accepted=!status.busy;
    if (accepted) status.busy=true;
    xSemaphoreGive(guard);
    if (accepted && xQueueSend(pairings,&pairing,0)!=pdTRUE) {
        accepted=false;
        report("A pairing request is already pending.",false);
    }
    memset(&pairing,0,sizeof pairing);
    return accepted;
}

static esp_err_t save_snapshot(const snapshot_t *value)
{
    nvs_handle_t nvs;
    esp_err_t err=nvs_open_from_partition("notes","remote",NVS_READWRITE,&nvs);
    if (err!=ESP_OK) return err;
    err=nvs_set_blob(nvs,"snapshot",value,sizeof *value);
    if (err==ESP_OK) err=nvs_commit(nvs);
    nvs_close(nvs);
    return err;
}

typedef struct { char *body; size_t size; bool overflow; } response_t;
static esp_err_t http_event(esp_http_client_event_t *event)
{
    response_t *response=event->user_data;
    if (event->event_id==HTTP_EVENT_ON_DATA) {
        if (event->data_len<0 || response->size+(size_t)event->data_len>MESSAGE_JSON_MAX) {
            response->overflow=true;
            return ESP_FAIL;
        }
        memcpy(response->body+response->size,event->data,event->data_len);
        response->size+=event->data_len;
    }
    return ESP_OK;
}

static esp_err_t fetch(const message_pairing_t *pairing,message_batch_t *batch,int *http_status,
                       bool *transport_failed,bool *tls_failed)
{
    char url[180],request[96];
    snprintf(url,sizeof url,"%s/rest/v1/rpc/device_quotes",pairing->url);
    snprintf(request,sizeof request,"{\"device_token\":\"%s\"}",pairing->device_token);
    response_t response={.body=malloc(MESSAGE_JSON_MAX+1)};
    if (!response.body) return ESP_ERR_NO_MEM;
    esp_http_client_config_t config={
        .url=url,.method=HTTP_METHOD_POST,.timeout_ms=15000,
        .crt_bundle_attach=esp_crt_bundle_attach,.disable_auto_redirect=true,
        .event_handler=http_event,.user_data=&response,.buffer_size=1024,
    };
    esp_http_client_handle_t client=esp_http_client_init(&config);
    esp_err_t err=ESP_ERR_NO_MEM;
    if (client) {
        err=esp_http_client_set_header(client,"Content-Type","application/json");
        if (err==ESP_OK) err=esp_http_client_set_header(client,"apikey",pairing->publishable_key);
        if (err==ESP_OK) err=esp_http_client_set_post_field(client,request,strlen(request));
        if (err==ESP_OK) err=esp_http_client_perform(client);
        *transport_failed=err!=ESP_OK;
        if (err!=ESP_OK) {
            int tls_error=0,verify_flags=0;
            esp_http_client_get_and_clear_last_tls_error(client,&tls_error,&verify_flags);
            *tls_failed=tls_error || verify_flags;
            if (tls_error || verify_flags)
                ESP_LOGW(TAG,"TLS verification: error=%d flags=0x%x time=%lld",
                         tls_error,(unsigned)verify_flags,(long long)time(NULL));
        }
        *http_status=esp_http_client_get_status_code(client);
        if (err==ESP_OK && (*http_status!=200 || response.overflow || !esp_http_client_is_complete_data_received(client))) err=ESP_FAIL;
        if (err==ESP_OK && !message_parse_batch(response.body,response.size,batch)) err=ESP_ERR_INVALID_RESPONSE;
        esp_http_client_cleanup(client);
    }
    memset(request,0,sizeof request);
    free(response.body);
    return err;
}

static void sync_task(void *unused)
{
    esp_err_t storage=nvs_flash_init_partition("notes");
    bool have_snapshot=false;
    if (storage==ESP_OK) {
        nvs_handle_t nvs;
        if (nvs_open_from_partition("notes","remote",NVS_READONLY,&nvs)==ESP_OK) {
            size_t size=0;
            esp_err_t err=nvs_get_blob(nvs,"snapshot",NULL,&size);
            if (err==ESP_OK && size==sizeof snapshot) {
                err=nvs_get_blob(nvs,"snapshot",&snapshot,&size);
            } else err=ESP_ERR_INVALID_SIZE;
            nvs_close(nvs);
            have_snapshot=err==ESP_OK && size==sizeof snapshot && snapshot.version==SNAPSHOT_VERSION &&
                message_pairing_valid(&snapshot.pairing) && message_batch_valid(&snapshot.batch);
            if (have_snapshot) { publish(&snapshot.batch); report("Cached messages loaded. Waiting for Wi-Fi.",false); }
        }
    } else ESP_LOGE(TAG,"Message storage unavailable: %s",esp_err_to_name(storage));
    if (!have_snapshot) report("Not paired. Upload a pairing file from dashboard Settings.",false);
    bool time_started=false,clock_ready=false,was_connected=false,pending=false;
    int64_t next_sync=0,pair_deadline=0,next_clock_retry=0;
    for (;;) {
        message_pairing_t pairing;
        if (xQueueReceive(pairings,&pairing,pdMS_TO_TICKS(500))==pdTRUE) {
            memset(&candidate,0,sizeof candidate);
            candidate.version=SNAPSHOT_VERSION;
            candidate.pairing=pairing;
            memset(&pairing,0,sizeof pairing);
            pending=true;
            pair_deadline=esp_timer_get_time()+90LL*1000000;
            next_sync=0;
            next_clock_retry=0;
            report("Pairing: waiting for Wi-Fi and a valid clock.",true);
        }
        wifi_setup_status_t wifi;
        wifi_setup_status(&wifi);
        int64_t now=esp_timer_get_time();
        if (pending && now>=pair_deadline) {
            pending=false;
            memset(&candidate,0,sizeof candidate);
            report(!wifi.connected?"Pairing timed out: home Wi-Fi is disconnected. Connect Wi-Fi and upload again.":
                   !clock_ready?"Clock sync timed out. Allow NTP (UDP 123) on your router, then upload again.":
                   "Pairing timed out reaching Supabase. Check internet access and upload again.",false);
        }
        if (wifi.connected && !was_connected) { next_sync=0; next_clock_retry=0; }
        was_connected=wifi.connected;
        if (!wifi.connected || (!have_snapshot && !pending)) continue;
        if (!time_started) {
            esp_sntp_config_t config=ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
            esp_err_t err=esp_netif_sntp_init(&config);
            if (err!=ESP_OK) { ESP_LOGW(TAG,"Clock setup: %s",esp_err_to_name(err)); continue; }
            time_started=true;
            next_clock_retry=now+30LL*1000000;
        }
        // Wait for an actual SNTP result, not a hard-coded calendar date.
        // TLS certificate date verification remains enabled.
        if (!clock_ready) {
            clock_ready=esp_netif_sntp_sync_wait(0)==ESP_OK;
            if (!clock_ready) {
                report("Waiting for network time. If this persists, allow NTP (UDP 123) on your router.",pending);
                if (now>=next_clock_retry) {
                    esp_err_t err=esp_netif_sntp_start();
                    if (err!=ESP_OK) ESP_LOGW(TAG,"Clock retry: %s",esp_err_to_name(err));
                    next_clock_retry=now+30LL*1000000;
                }
                continue;
            }
        }
        if (now<next_sync) continue;
        bool pairing_request=pending;
        if (!pending) { memset(&candidate,0,sizeof candidate); candidate.version=SNAPSHOT_VERSION; candidate.pairing=snapshot.pairing; }
        report(pairing_request?"Checking the device credential...":"Synchronizing messages...",true);
        int code=0;
        bool transport_failed=false,tls_failed=false;
        esp_err_t err=fetch(&candidate.pairing,&candidate.batch,&code,&transport_failed,&tls_failed);
        if (err==ESP_OK) {
            bool changed=!have_snapshot || memcmp(&snapshot,&candidate,sizeof snapshot)!=0;
            if (storage!=ESP_OK) err=storage;
            else if (changed) err=save_snapshot(&candidate);
            if (err==ESP_OK) {
                snapshot=candidate;
                have_snapshot=true;
                publish(&snapshot.batch);
                report("Connected to your dashboard. Messages are saved for offline use.",false);
                ESP_LOGI(TAG,"Synchronized %u messages",(unsigned)snapshot.batch.count);
            } else report("Could not save messages. Previous pairing and cache are unchanged.",false);
        } else {
            bool retry=pairing_request && sync_retryable(code,transport_failed) &&
                       esp_timer_get_time()+RETRY_DELAY<pair_deadline;
            const char *failure=code==401 || code==403?"Device credential rejected. Create a new pairing file in Settings.":
                   code==404?"Device endpoint is missing. Apply the Supabase migration first.":
                   tls_failed?"Secure connection failed. Check network access and the device clock.":
                   code<=0?"Cannot reach Supabase. Check internet access and DNS.":
                   code==429?"Supabase rate limit reached. Try again shortly.":
                   code>=500?"Supabase is temporarily unavailable.":
                   err==ESP_ERR_INVALID_RESPONSE?"Unexpected device response. Check the device quote migration.":
                   "Synchronization failed. Previous messages remain available offline.";
            char detail[sizeof status.message];
            snprintf(detail,sizeof detail,"%s%s",failure,retry?" Retrying...":"");
            report(detail,retry);
            ESP_LOGW(TAG,"Sync failed: %s, HTTP %d",esp_err_to_name(err),code);
            if (retry) {
                // Retain the uploaded credential until success, a permanent
                // error, or the deadline. Never overwrite the working snapshot.
                next_sync=esp_timer_get_time()+RETRY_DELAY;
                continue;
            }
        }
        pending=false;
        memset(&candidate,0,sizeof candidate);
        next_sync=esp_timer_get_time()+FIVE_MINUTES;
    }
}

esp_err_t message_sync_start(void (*changed)(void))
{
    if (guard) return ESP_ERR_INVALID_STATE;
    guard=xSemaphoreCreateMutex();
    pairings=xQueueCreate(1,sizeof(message_pairing_t));
    if (!guard || !pairings) return ESP_ERR_NO_MEM;
    ui_changed=changed;
    library.count=sizeof notes/sizeof notes[0];
    // Built-in notes use explicit line breaks; remote messages use plain ASCII.
    for (unsigned i=0;i<library.count;i++) snprintf(library.text[i],sizeof library.text[i],"%s",notes[i]);
    status.count=library.count;
    if (xTaskCreate(sync_task,"message_sync",12288,NULL,2,NULL)!=pdPASS) return ESP_ERR_NO_MEM;
    return ESP_OK;
}

#include "setup_portal.h"
#include "setup_address.h"
#include "wifi_setup.h"
#include "message_sync.h"
#include "esp_http_server.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"
#include "lwip/sockets.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static httpd_handle_t server;
static EventGroupHandle_t dns_events;
static bool (*submit_credentials)(const wifi_credentials_t *, const char *);
static int dns_socket=-1;
#define DNS_STOP 1
#define DNS_DONE 2
extern const char html_start[] asm("_binary_setup_html_start");
extern const char html_end[] asm("_binary_setup_html_end");

static bool local_request(httpd_req_t *r)
{
    struct sockaddr_storage addr={0};
    socklen_t len=sizeof addr;
    return getsockname(httpd_req_to_sockfd(r),(struct sockaddr *)&addr,&len)==0 &&
           setup_address_is_ap(&addr,len);
}

static esp_err_t get_page(httpd_req_t *r)
{
    if (!local_request(r)) return httpd_resp_send_err(r,HTTPD_403_FORBIDDEN,"Setup hotspot only");
    httpd_resp_set_hdr(r,"Cache-Control","no-store");
    if (!strcmp(r->uri,"/sync-status")) {
        message_sync_status_t s;
        message_sync_status(&s);
        char body[256];
        snprintf(body,sizeof body,"{\"paired\":%s,\"busy\":%s,\"count\":%u,\"message\":\"%s\"}",
                 s.paired?"true":"false",s.busy?"true":"false",s.count,s.message);
        httpd_resp_set_type(r,"application/json");
        return httpd_resp_sendstr(r,body);
    }
    if (!strcmp(r->uri,"/status")) {
        wifi_setup_status_t s;
        wifi_setup_status(&s);
        // Only constant messages and generated hex tokens enter this JSON.
        char body[256];
        snprintf(body,sizeof body,"{\"setup\":%s,\"connected\":%s,\"message\":\"%s\",\"token\":\"%s\"}",
                 s.setup?"true":"false",s.connected?"true":"false",s.message,s.token);
        httpd_resp_set_type(r,"application/json");
        return httpd_resp_sendstr(r,body);
    }
    if (strcmp(r->uri,"/")) {
        httpd_resp_set_status(r,"302 Found");
        httpd_resp_set_hdr(r,"Location","http://192.168.4.1/");
        return httpd_resp_sendstr(r,"Open e-paper-note Wi-Fi setup");
    }
    httpd_resp_set_type(r,"text/html; charset=utf-8");
    httpd_resp_set_hdr(r,"X-Frame-Options","DENY");
    return httpd_resp_send(r,html_start,html_end-html_start);
}

static esp_err_t configure(httpd_req_t *r)
{
    if (!local_request(r)) return httpd_resp_send_err(r,HTTPD_403_FORBIDDEN,"Setup hotspot only");
    if (r->content_len<=0 || r->content_len>=512)
        return httpd_resp_send_err(r,HTTPD_400_BAD_REQUEST,"Invalid form length");
    char body[512]={0};
    int used=0;
    while (used<r->content_len) {
        int got=httpd_req_recv(r,body+used,r->content_len-used);
        if (got<=0) {
            memset(body,0,sizeof body);
            return httpd_resp_send_err(r,HTTPD_408_REQ_TIMEOUT,"Please submit again");
        }
        used+=got;
    }
    wifi_setup_status_t s;
    wifi_setup_status(&s);
    wifi_credentials_t credentials={0};
    bool valid=s.setup && setup_parse_form(body,used,s.token,&credentials);
    memset(body,0,sizeof body);
    if (!valid) return httpd_resp_send_err(r,HTTPD_400_BAD_REQUEST,
        "Check network name and password (8-63 characters, or blank for an open network). Reload if setup expired.");
    bool accepted=submit_credentials(&credentials,s.token);
    memset(&credentials,0,sizeof credentials);
    httpd_resp_set_hdr(r,"Cache-Control","no-store");
    if (!accepted) {
        httpd_resp_set_status(r,"503 Service Unavailable");
        return httpd_resp_sendstr(r,"Already connecting. Please wait and try again.");
    }
    return httpd_resp_sendstr(r,"Connecting. Stay on this page; your previous network is kept until this one works.");
}

static esp_err_t pair_device(httpd_req_t *r)
{
    if (!local_request(r)) return httpd_resp_send_err(r,HTTPD_403_FORBIDDEN,"Setup hotspot only");
    wifi_setup_status_t state;
    wifi_setup_status(&state);
    char token[33]={0};
    if (!state.setup || httpd_req_get_hdr_value_str(r,"X-Setup-Token",token,sizeof token)!=ESP_OK || strcmp(token,state.token))
        return httpd_resp_send_err(r,HTTPD_403_FORBIDDEN,"Reload the setup page and try again");
    if (r->content_len<=0 || r->content_len>2048)
        return httpd_resp_send_err(r,HTTPD_400_BAD_REQUEST,"Invalid pairing file");
    char *body=malloc(r->content_len);
    if (!body) return httpd_resp_send_err(r,HTTPD_500_INTERNAL_SERVER_ERROR,"Not enough memory");
    int used=0;
    while (used<r->content_len) {
        int got=httpd_req_recv(r,body+used,r->content_len-used);
        if (got<=0) {
            memset(body,0,r->content_len); free(body);
            return httpd_resp_send_err(r,HTTPD_408_REQ_TIMEOUT,"Please upload again");
        }
        used+=got;
    }
    bool accepted=message_sync_pair(body,used);
    memset(body,0,used); free(body);
    httpd_resp_set_hdr(r,"Cache-Control","no-store");
    if (!accepted) return httpd_resp_send_err(r,HTTPD_400_BAD_REQUEST,"Invalid pairing file or synchronization in progress. Try again shortly.");
    httpd_resp_set_status(r,"202 Accepted");
    return httpd_resp_sendstr(r,"Pairing file accepted. Waiting for a connection to your dashboard...");
}

static void dns_task(void *unused)
{
    uint8_t packet[512];
    while (!(xEventGroupGetBits(dns_events)&DNS_STOP)) {
        struct sockaddr_in client;
        socklen_t len=sizeof client;
        int n=recvfrom(dns_socket,packet,sizeof packet,0,(struct sockaddr *)&client,&len);
        if (n<=0) continue;
        size_t reply=setup_dns_reply(packet,n,sizeof packet);
        if (reply) sendto(dns_socket,packet,reply,0,(struct sockaddr *)&client,len);
    }
    close(dns_socket);
    dns_socket=-1;
    xEventGroupSetBits(dns_events,DNS_DONE);
    vTaskDelete(NULL);
}

esp_err_t setup_portal_start(bool (*submit)(const wifi_credentials_t *, const char *))
{
    submit_credentials=submit;
    if (!dns_events) dns_events=xEventGroupCreate();
    if (!dns_events) return ESP_ERR_NO_MEM;
    xEventGroupClearBits(dns_events,DNS_STOP|DNS_DONE);
    dns_socket=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);
    if (dns_socket<0) return ESP_FAIL;
    struct timeval timeout={.tv_sec=0,.tv_usec=250000};
    setsockopt(dns_socket,SOL_SOCKET,SO_RCVTIMEO,&timeout,sizeof timeout);
    struct sockaddr_in addr={.sin_family=AF_INET,.sin_port=htons(53),
                             .sin_addr.s_addr=inet_addr("192.168.4.1")};
    if (bind(dns_socket,(struct sockaddr *)&addr,sizeof addr)!=0) {
        close(dns_socket); dns_socket=-1; return ESP_FAIL;
    }
    if (xTaskCreate(dns_task,"setup_dns",3072,NULL,2,NULL)!=pdPASS) {
        close(dns_socket); dns_socket=-1; return ESP_ERR_NO_MEM;
    }
    httpd_config_t cfg=HTTPD_DEFAULT_CONFIG();
    cfg.uri_match_fn=httpd_uri_match_wildcard;
    cfg.lru_purge_enable=true;
    cfg.stack_size=6144;
    cfg.recv_wait_timeout=3;
    cfg.send_wait_timeout=3;
    esp_err_t err=httpd_start(&server,&cfg);
    if (err==ESP_OK) {
        httpd_uri_t post={.uri="/configure",.method=HTTP_POST,.handler=configure};
        httpd_uri_t pair={.uri="/pair",.method=HTTP_POST,.handler=pair_device};
        httpd_uri_t get={.uri="/*",.method=HTTP_GET,.handler=get_page};
        err=httpd_register_uri_handler(server,&post);
        if (err==ESP_OK) err=httpd_register_uri_handler(server,&pair);
        if (err==ESP_OK) err=httpd_register_uri_handler(server,&get);
    }
    if (err!=ESP_OK) setup_portal_stop();
    return err;
}

void setup_portal_stop(void)
{
    if (server) { httpd_stop(server); server=NULL; }
    if (dns_socket>=0) {
        xEventGroupSetBits(dns_events,DNS_STOP);
        xEventGroupWaitBits(dns_events,DNS_DONE,pdFALSE,pdTRUE,portMAX_DELAY);
    }
}

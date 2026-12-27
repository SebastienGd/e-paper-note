#pragma once
#include <stdbool.h>
#include "esp_err.h"

typedef struct {
    bool setup;
    bool connected;
    char ssid[24];
    char password[16];
    char message[96];
    char token[33];
} wifi_setup_status_t;

// Callback runs in the network task; enqueue UI work, never access the panel here.
esp_err_t wifi_setup_start(void (*changed)(void));
void wifi_setup_request(void);
void wifi_setup_status(wifi_setup_status_t *status);

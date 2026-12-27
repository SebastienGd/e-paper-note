#pragma once
#include "esp_err.h"
#include "setup_protocol.h"

esp_err_t setup_portal_start(bool (*submit)(const wifi_credentials_t *, const char *));
void setup_portal_stop(void);

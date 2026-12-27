#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    char ssid[33];
    char password[65];
} wifi_credentials_t;

bool setup_parse_form(const char *body, size_t len, const char *token,
                      wifi_credentials_t *credentials);
// Returns response length, or zero for malformed/unsupported DNS packets.
size_t setup_dns_reply(uint8_t *packet, size_t len, size_t capacity);

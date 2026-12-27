#pragma once
#include "esp_err.h"
#include <stdbool.h>
#include <stddef.h>
#include "message_model.h"

typedef struct { bool paired; bool busy; unsigned count; char message[120]; } message_sync_status_t;
esp_err_t message_sync_start(void (*changed)(void));
void message_sync_current(char out[MESSAGE_LENGTH+1],char author[MESSAGE_AUTHOR_LENGTH+1],char date[11],bool advance);
void message_sync_status(message_sync_status_t *out);
// Nonblocking; persists a new pairing only after a verified successful response.
bool message_sync_pair(const char *json,size_t length);

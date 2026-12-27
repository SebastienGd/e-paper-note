#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#define MESSAGE_MAX 64
#define MESSAGE_LENGTH 80
#define MESSAGE_AUTHOR_LENGTH 40
#define MESSAGE_JSON_MAX 24576

typedef struct {
    uint32_t count;
    char text[MESSAGE_MAX][MESSAGE_LENGTH+1];
    char author[MESSAGE_MAX][MESSAGE_AUTHOR_LENGTH+1];
    char date[MESSAGE_MAX][11];
} message_batch_t;
typedef struct {
    char url[128];
    char publishable_key[768];
    char device_token[65];
} message_pairing_t;

bool message_parse_batch(const char *json,size_t size,message_batch_t *out);
bool message_parse_pairing(const char *json,size_t size,message_pairing_t *out);
bool message_pairing_valid(const message_pairing_t *pairing);
bool message_batch_valid(const message_batch_t *batch);
// Start a new cycle, counting the currently displayed text as already seen.
void message_cycle_reset(const message_batch_t *batch,const char *current,uint64_t *seen);
// Visit every message once per cycle; avoid consecutive repeats across cycles.
unsigned message_choose(const message_batch_t *batch,const char *previous,uint64_t *seen,uint32_t random);

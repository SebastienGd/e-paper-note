#pragma once
#include <stdint.h>
#include <stdbool.h>
#define FRAME_BYTES (250 * 16)
bool render(uint8_t *frame, const char *text, bool flip);
bool render_quote(uint8_t *frame, const char *text, const char *author, const char *date, bool flip);
bool panel_start(void);
bool panel_show(const uint8_t *frame);

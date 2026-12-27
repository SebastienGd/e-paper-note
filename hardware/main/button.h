#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef enum { BUTTON_NONE, BUTTON_SHORT, BUTTON_LONG } button_event_t;
typedef struct {
    bool held, long_sent;
    unsigned samples;
    uint32_t pressed_at;
} button_state_t;

// Called every 10 ms; unsigned subtraction remains valid across clock wrap.
static inline button_event_t button_update(button_state_t *s, bool down, uint32_t now)
{
    if (down==s->held) s->samples=0;
    else if (++s->samples>=4) {
        s->held=down;
        s->samples=0;
        if (down) { s->pressed_at=now; s->long_sent=false; }
        else if (!s->long_sent) return BUTTON_SHORT;
    }
    if (s->held && down && !s->long_sent && (uint32_t)(now-s->pressed_at)>=5000) {
        s->long_sent=true;
        return BUTTON_LONG;
    }
    return BUTTON_NONE;
}

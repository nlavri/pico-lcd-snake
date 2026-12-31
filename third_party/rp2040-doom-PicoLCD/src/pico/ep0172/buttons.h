#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint32_t started;
    bool tracking;
    bool consumed;
} ep0172_button_t;

typedef enum { EP_IDLE, EP_USE, EP_WEAPON } ep0172_action_t;

// Taps cycle weapons on release. A hold uses a switch or door once.
// Ignore the rest of a menu chord until both buttons have been released.
static inline ep0172_action_t ep0172_button_update(ep0172_button_t *state,
                                                   bool down, bool cancelled,
                                                   uint32_t now)
{
    if (cancelled) {
        state->tracking = false;
        state->consumed = down;
    } else if (!down) {
        bool tracked = state->tracking;
        state->tracking = state->consumed = false;
        if (tracked) return now - state->started >= 400000u ? EP_USE : EP_WEAPON;
    } else if (!state->consumed) {
        if (!state->tracking) {
            state->started = now;
            state->tracking = true;
        } else if (now - state->started >= 400000u) {
            state->tracking = false;
            state->consumed = true;
            return EP_USE;
        }
    }
    return EP_IDLE;
}

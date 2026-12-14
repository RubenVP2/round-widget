#pragma once

#include "esp_err.h"

typedef enum {
    BUTTON_EVENT_CLICK,        // one short press (reported after the double-click window)
    BUTTON_EVENT_DOUBLE_CLICK, // two short presses within BUTTON_DOUBLE_CLICK_MS
    BUTTON_EVENT_HOLD_START,   // held for BUTTON_HOLD_MS: a long press may be coming
    BUTTON_EVENT_LONG_PRESS,   // held for BUTTON_LONG_PRESS_MS, fired once while still held
    BUTTON_EVENT_HOLD_END,     // let go after HOLD_START, before LONG_PRESS
} button_event_t;

typedef void (*button_cb_t)(button_event_t event);

#define BUTTON_HOLD_MS         350
#define BUTTON_LONG_PRESS_MS   2200
#define BUTTON_DOUBLE_CLICK_MS 300

// Start a small task that debounces the BOOT button and reports events.
esp_err_t button_init(button_cb_t cb);

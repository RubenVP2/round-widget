#pragma once

#include "esp_err.h"

typedef enum {
    BUTTON_EVENT_CLICK,      // short press, released before the long-press delay
    BUTTON_EVENT_LONG_PRESS, // held for BUTTON_LONG_PRESS_MS, fired once while still held
} button_event_t;

typedef void (*button_cb_t)(button_event_t event);

#define BUTTON_LONG_PRESS_MS 800

// Start a small task that debounces the BOOT button and reports events.
esp_err_t button_init(button_cb_t cb);

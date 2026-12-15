#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "lvgl.h"

// Bring up SPI, the GC9A01 panel and LVGL.
// The backlight is wired always-on on this board: it cannot be dimmed.
esp_err_t display_init(void);

// LVGL is not thread safe: wrap any LVGL call made outside LVGL timers.
bool display_lock(void);
void display_unlock(void);

// Capture the current screen strip-by-strip (RGB565 little-endian, no full-screen buffer).
// Must be called with display_lock() held from the LVGL task.
typedef bool (*display_strip_cb_t)(int x, int y, int w, int h, const uint16_t *pixels, void *ctx);
bool display_capture(display_strip_cb_t cb, void *ctx);

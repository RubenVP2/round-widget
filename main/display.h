#pragma once

#include "esp_err.h"
#include "lvgl.h"

// Bring up SPI, the GC9A01 panel and LVGL.
// The backlight is wired always-on on this board: it cannot be dimmed.
esp_err_t display_init(void);

// LVGL is not thread safe: wrap any LVGL call made outside LVGL timers.
bool display_lock(void);
void display_unlock(void);

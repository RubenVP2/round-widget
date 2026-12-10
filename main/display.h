#pragma once

#include "esp_err.h"
#include "lvgl.h"

// Bring up SPI, the GC9A01 panel, the backlight and LVGL.
esp_err_t display_init(void);

// Backlight level, 0..100 %.
void display_set_brightness(int percent);

// LVGL is not thread safe: wrap any LVGL call made outside LVGL timers.
bool display_lock(void);
void display_unlock(void);

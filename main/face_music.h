// Dedicated Now Playing face for Spotify tracks and podcasts.
// Call with display_lock() held.
#pragma once

#include <stdint.h>
#include "hearing.h"
#include "lvgl.h"

lv_obj_t *face_music_create(void);
void face_music_update(const hearing_t *h, const uint16_t *bands, uint32_t now_ms);

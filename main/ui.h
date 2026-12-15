#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "audio.h"
#include "display.h"
#include "hearing.h"

typedef struct {
    hear_config_t hear;
    uint16_t dance_onsets;
    uint16_t dance_window_ms;
    uint16_t dance_min_avg;
} ui_audio_cfg_t;

typedef struct {
    int face_index;
    const char *face_name;
    const char *mood;
    const char *act;
    int level;
    int avg;
    const char *sound_kind;
    int centroid;
    int tonal;
    int pitch_hz;
    int angle;
    int glow;
    uint16_t bands[AUDIO_BANDS];
    uint32_t heap_free;
    uint32_t uptime_ms;
} ui_status_t;

// All functions below must be called with display_lock() held, except ui_request_screenshot().

// Build every face and show the companion.
void ui_init(void);

// Button actions.
void ui_click(void);         // pet the companion, or go back to it from another face
void ui_double_click(void);  // next face
void ui_hold_start(void);    // button held: the companion purrs, a gauge fills
void ui_hold_end(void);      // let go before the gauge is full
void ui_long_press(void);    // gauge full: companion goes to sleep / wakes up

// Face & scene navigation.
int ui_face_count(void);
const char *ui_face_name(int index);
int ui_face_find(const char *name_or_index);
void ui_set_face(int index);
void ui_prev_face(void);
bool ui_play_scene(const char *name);

// Status and live audio configuration.
void ui_get_status(ui_status_t *out);
void ui_audio_cfg_defaults(ui_audio_cfg_t *cfg);
void ui_get_audio_cfg(ui_audio_cfg_t *out);
void ui_set_audio_cfg(const ui_audio_cfg_t *cfg);

// Thread-safe screenshot request (do NOT hold display_lock()).
bool ui_request_screenshot(display_strip_cb_t cb, void *ctx, uint32_t timeout_ms);

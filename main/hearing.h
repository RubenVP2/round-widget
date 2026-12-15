// What the companion makes of the sound in the room: beats, the kind of sound
// (voice, music, a whistle, a knock, steady noise), its pitch, and where the
// glow on the edge of the screen goes.
// Plain C, no LVGL and no ESP-IDF, so it can be unit tested on a PC.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define HEAR_BANDS 24
#define HEAR_MAX   1000

typedef enum {
    HEAR_SILENCE,
    HEAR_VOICE,    // irregular syllables in the mid range
    HEAR_MUSIC,    // regular beats
    HEAR_WHISTLE,  // one clear pitch
    HEAR_KNOCK,    // a clap, a knock, a bang: loud and broadband
    HEAR_NOISE,    // steady sound (fan, traffic)
} hear_kind_t;

typedef struct {
    int level;              // 0..HEAR_MAX
    const uint16_t *bands;  // HEAR_BANDS values 0..HEAR_MAX, lows first
    int tonal;              // 0..1000, share of the power in the strongest peak
    int pitch_hz;           // frequency of that peak
} hear_input_t;

typedef struct {
    uint16_t quiet;           // default 70   (0..1000)
    uint16_t onset_level;     // default 250  (0..1000)
    uint16_t onset_jump;      // default 200  (0..1000)
    uint16_t onset_gap_ms;    // default 180  (50..2000)
    uint16_t knock_bands;     // default 12   (1..24)
    uint16_t knock_band_min;  // default 250  (0..1000)
    uint16_t whistle_tonal;   // default 550  (100..1000)
    uint16_t whistle_level;   // default 150  (0..1000)
    uint16_t whistle_lo_hz;   // default 400  (100..6000)
    uint16_t whistle_hi_hz;   // default 4500 (200..7500)
    uint16_t voice_mod_pct;   // default 32   (5..200)
    uint16_t voice_cent_lo;   // default 120  (0..1000)
    uint16_t voice_cent_hi;   // default 620  (0..1000)
    uint16_t beat_window_ms;  // default 4200 (1000..10000)
    uint16_t beat_min;        // default 5    (2..8)
} hear_config_t;

typedef struct {
    // ----- results, valid after hearing_step -----
    int level;           // this frame
    int prev_level;      // previous frame
    int avg;             // ~1 s average, before this frame
    bool onset;          // a beat or a bang starts this frame
    bool knock;          // ...and it is broadband: a clap, a knock
    hear_kind_t kind;
    int centroid;        // 0 (lows) .. 1000 (highs)
    int pitch;           // 0 (low) .. 1000 (high), follows the whistle
    int angle;           // where the glow sits: degrees, 0 = top, clockwise
    int glow;            // 0..1000

    // ----- config -----
    hear_config_t cfg;

    // ----- state -----
    uint32_t now, last_onset, knock_until;
    int32_t avg_x16;
    uint32_t onsets[8];
    uint8_t onset_idx;
    int16_t hist[40];    // levels of the last 1.6 s
    uint8_t hist_idx, hist_n;
    int angle_x16;
    int side;            // +1 right, -1 left
    bool has_direction;  // a real direction is known (see hearing_set_direction)
    int direction;
    uint32_t rng;
} hearing_t;

void hearing_init(hearing_t *h, uint32_t seed);

void hearing_config_defaults(hear_config_t *cfg);
void hearing_set_config(hearing_t *h, const hear_config_t *cfg);
void hearing_get_config(const hearing_t *h, hear_config_t *out);

// Advance one frame (25 fps).
void hearing_step(hearing_t *h, uint32_t now_ms, const hear_input_t *in);

// Feed a real direction of arrival, -90 (left) .. 0 (in front) .. 90 (right),
// for when the board gets two separate microphones. Without it, the glow's
// angle comes from the spectrum: lows at the bottom, highs at the top.
void hearing_set_direction(hearing_t *h, bool known, int azimuth_deg);

const char *hear_kind_name(hear_kind_t kind);

// The glow colour for each kind of sound, 0xRRGGBB.
uint32_t hear_kind_color(hear_kind_t kind);

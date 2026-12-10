// The companion's "brain": turns sound levels and button presses into a mood
// and a target pose for the face. Plain C, no LVGL and no ESP-IDF, so it can
// be unit tested on a PC.
#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    PET_IDLE,       // looks around, blinks
    PET_LISTEN,     // some sound: eyes wide open, looking up a little
    PET_SURPRISED,  // sudden loud noise
    PET_HAPPY,      // petted (button click)
    PET_EXCITED,    // petted a lot
    PET_DANCE,      // rhythmic sound: happy eyes, bouncing on the beats
    PET_GRUMPY,     // startled too often
    PET_DROWSY,     // long silence
    PET_SLEEP,      // longer silence, or put to bed with a long press
    PET_WAKING,     // just woken up
} pet_mood_t;

// Everything the face renderer needs. Sizes in pixels.
typedef struct {
    int16_t eye_w, eye_h;
    int16_t gap;                      // distance between the eye centres
    int16_t look_x, look_y;           // gaze offset
    int16_t face_y;                   // bounce offset
    uint8_t lid_top;                  // % of the eye hidden from the top (sleepy, grumpy)
    uint8_t lid_bottom;               // % hidden from the bottom by a curve (happy "^ ^")
    uint8_t blink;                    // % closed by a blink
    uint8_t cheeks;                   // blush opacity 0..255
    uint8_t left_scale, right_scale;  // % size of each eye (curious look)
    uint8_t zzz;                      // 1 = sleeping, show floating z's
    uint32_t color;                   // eye colour 0xRRGGBB
} pet_pose_t;

typedef void (*pet_chirp_fn)(int freq_start_hz, int freq_end_hz, int duration_ms);

typedef struct {
    pet_mood_t mood;
    uint32_t mood_since, mood_until, now;
    pet_chirp_fn chirp;
    uint32_t rng;

    // sound analysis
    int32_t avg_x16;                  // slow average of the level, x16
    uint32_t quiet_ms, last_sound, last_onset;
    uint32_t onsets[8];
    uint8_t onset_idx;
    uint32_t surprises[3];
    uint8_t surprise_idx;
    uint32_t clicks[4];
    uint8_t click_idx;

    // idle life
    uint32_t next_blink, blink_start;
    uint8_t blink_count;
    uint32_t next_glance, curious_until;
    int16_t glance_x, glance_y;
    bool curious_left;

    // bounce spring, x16 fixed point
    int32_t bounce_y, bounce_v;

    pet_pose_t pose;
} pet_brain_t;

void pet_brain_init(pet_brain_t *b, uint32_t seed, pet_chirp_fn chirp);

// Advance to `now_ms` with the current sound level (0..1000).
void pet_brain_step(pet_brain_t *b, uint32_t now_ms, int level);

// Button: a click pets it (or wakes it up).
void pet_brain_click(pet_brain_t *b);

// Button: long press puts it to bed, or wakes it. Returns true if now asleep.
bool pet_brain_toggle_sleep(pet_brain_t *b);

const pet_pose_t *pet_brain_pose(const pet_brain_t *b);
const char *pet_mood_name(pet_mood_t mood);

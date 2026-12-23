// The companion's "brain": turns what it hears, the button and the world
// (time, weather, network) into a mood and a target pose for the face.
// Plain C, no LVGL and no ESP-IDF, so it can be unit tested on a PC.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "hearing.h"

typedef enum {
    PET_IDLE,       // looks around, blinks
    PET_LISTEN,     // some sound: eyes wide open, looking up a little
    PET_SURPRISED,  // sudden loud noise
    PET_HAPPY,      // petted (button click), or a double clap
    PET_EXCITED,    // petted a lot
    PET_DANCE,      // rhythmic sound: happy eyes, swaying on the beats
    PET_GRUMPY,     // startled too often
    PET_DROWSY,     // long silence
    PET_SLEEP,      // longer silence, or put to bed with a long press
    PET_WAKING,     // just woken up
} pet_mood_t;

// Short scenes played on top of the mood.
typedef enum {
    PET_ACT_NONE,
    PET_ACT_WHISTLE,  // following a whistle with its eyes
    PET_ACT_ECHO,     // chirping the whistled tune back
    PET_ACT_PURR,     // button held
    PET_ACT_SNEEZE,
    PET_ACT_YAWN,
    PET_ACT_WINK,     // answered a double clap
    PET_ACT_CLOCK,    // eyes turned into the time
} pet_act_t;

typedef enum { WEATHER_CLEAR, WEATHER_RAIN, WEATHER_COLD, WEATHER_HOT, WEATHER_STORM } pet_weather_t;
typedef enum { NET_NONE, NET_UP, NET_DOWN } pet_net_t;   // NONE = Wi-Fi not set up
typedef enum { MUSIC_NONE, MUSIC_TRACK, MUSIC_PODCAST, MUSIC_PAUSED } pet_music_state_t;

typedef struct {
    int minute_of_day;       // 0..1439, -1 while the time is unknown
    pet_weather_t weather;
    pet_net_t net;
    pet_music_state_t music;
    uint32_t music_color;    // 0xRRGGBB, 0 = default
    uint32_t music_seq;      // incremented when track/episode changes
} pet_world_t;

typedef enum { PET_MOUTH_SMILE, PET_MOUTH_GRIN, PET_MOUTH_OH, PET_MOUTH_POUT } pet_mouth_t;

#define PET_BLINK_SAME 255
#define PET_CONTOUR_MAX 48   // per-eye blink: follow the shared blink

// Everything the face renderer needs. Sizes in pixels.
typedef struct {
    int16_t eye_w, eye_h;
    int16_t gap;                      // distance between the eye centres
    int16_t look_x, look_y;           // gaze offset
    int16_t face_y;                   // bounce offset
    int8_t shake_x;                   // shiver, sneeze
    uint8_t lid_top;                  // % of the eye hidden from the top (sleepy, grumpy)
    uint8_t lid_bottom;               // % hidden from the bottom by a curve (happy "^ ^")
    uint8_t blink;                    // % closed by a blink
    uint8_t blink_l, blink_r;         // per eye, or PET_BLINK_SAME (a wink)
    uint8_t cheeks;                   // how much the freckles light up, 0..255
    uint8_t left_scale, right_scale;  // % size of each eye (curious look)
    uint8_t mouth;                    // pet_mouth_t
    uint8_t headphones;               // 1 = music is on: the headphones are on its head
    uint8_t zzz;                      // 1 = sleeping, show floating z's
    uint8_t digits;                   // 0..100: how far the eyes have turned into the time
    uint8_t charge;                   // 0..100: button-hold gauge on the edge, 0 = hidden
    uint8_t screen_flash;             // white over the whole screen (lightning), 0..255
    uint8_t led_flash;                // 1 = flash the LEDs white
    uint16_t halo_angle;              // edge glow: degrees, 0 = top, clockwise
    uint16_t halo_glow;               // 0..1000
    uint32_t halo_color;              // 0xRRGGBB
    uint32_t color;                   // eye colour 0xRRGGBB
} pet_pose_t;

// How the brain makes sounds. Every call queues; any may be NULL.
typedef struct {
    void (*chirp)(int freq_start_hz, int freq_end_hz, int duration_ms);
    void (*vibrato)(int freq_start_hz, int freq_end_hz, int duration_ms);
    void (*noise)(int center_hz, int duration_ms);
    void (*rest)(int duration_ms);
    void (*purr)(bool on);
} pet_voice_t;

typedef struct {
    pet_mood_t mood;
    pet_act_t act;
    uint32_t mood_since, mood_until, now;
    pet_voice_t voice;
    uint32_t rng;

    // sound
    uint32_t quiet_ms, last_sound;
    uint32_t surprises[3];
    uint8_t surprise_idx;
    uint32_t clicks[4];
    uint8_t click_idx;
    uint32_t last_knock;

    // idle life
    uint32_t next_blink, blink_start;
    uint8_t blink_count;
    uint32_t next_glance, curious_until;
    int16_t glance_x, glance_y;
    bool curious_left;

    // scenes
    bool whistling;
    uint32_t whistle_start, whistle_last;
    uint16_t contour[PET_CONTOUR_MAX];   // the whistled tune, pitch 0..1000
    uint8_t contour_n, contour_stride, contour_tick;
    uint32_t echo_until;
    int8_t dance_side;
    uint32_t squash_at;
    uint32_t wink_until, digits_at;
    uint32_t sneeze_at, next_sneeze, yawn_at;
    int yawn_slot;
    bool purring, holding;
    uint32_t hold_since;
    uint32_t led_flash_until, lightning_at, next_lightning;
    uint32_t shiver_until, next_shiver, look_up_until, next_look_up;
    pet_weather_t last_weather;

    // music
    pet_music_state_t last_music;
    uint32_t last_music_seq;
    uint32_t next_music_beat;
    uint32_t next_podcast_nod;
    uint16_t music_beat_ms;

    // bounce spring, x16 fixed point
    int32_t bounce_y, bounce_v;

    // dance config
    uint16_t dance_onsets;
    uint16_t dance_window_ms;
    uint16_t dance_min_avg;

    pet_pose_t pose;
} pet_brain_t;

void pet_brain_init(pet_brain_t *b, uint32_t seed, const pet_voice_t *voice);

// Advance to `now_ms`: what it hears (already stepped) and the world around.
void pet_brain_step(pet_brain_t *b, uint32_t now_ms, const hearing_t *h, const pet_world_t *w);

// Button: a click pets it (or wakes it up).
void pet_brain_click(pet_brain_t *b);

// Button held: purrs while held, a gauge fills on the edge.
void pet_brain_hold_start(pet_brain_t *b);
void pet_brain_hold_end(pet_brain_t *b);

// Button: long press (the gauge is full) puts it to bed, or wakes it. Returns true if now asleep.
bool pet_brain_toggle_sleep(pet_brain_t *b);

// Scenes on demand (console, tests).
void pet_brain_sneeze(pet_brain_t *b);
void pet_brain_yawn(pet_brain_t *b);
void pet_brain_show_time(pet_brain_t *b);
void pet_brain_wink(pet_brain_t *b);

void pet_brain_set_dance_config(pet_brain_t *b, uint16_t onsets, uint16_t window_ms, uint16_t min_avg);
void pet_brain_get_dance_config(const pet_brain_t *b, uint16_t *onsets, uint16_t *window_ms, uint16_t *min_avg);

const pet_pose_t *pet_brain_pose(const pet_brain_t *b);
const char *pet_mood_name(pet_mood_t mood);
const char *pet_act_name(pet_act_t act);

// Time from the start of a hold to the long press that fills the gauge.
#define PET_HOLD_START_MS 350
#define PET_HOLD_FULL_MS  2200

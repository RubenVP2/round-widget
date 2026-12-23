// What the companion knows about the world around it: the time of day, the
// weather, the network, and currently playing music.
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "pet_brain.h"

#define WORLD_MUSIC_STR_MAX 64

typedef struct {
    pet_music_state_t state;
    uint32_t seq;
    uint32_t color;
    uint32_t progress_ms;
    uint32_t duration_ms;
    uint32_t updated_ms;
    char title[WORLD_MUSIC_STR_MAX];
    char artist[WORLD_MUSIC_STR_MAX];
} world_music_t;

void world_get(pet_world_t *out);

// Local time, false while unknown.
bool world_time(int *hour, int *minute, int *second);

bool world_set_time(int hour, int minute, int second);
bool world_set_weather_name(const char *name);
bool world_set_net_name(const char *name);

const char *world_weather_name(void);
const char *world_net_name(void);

// Music / Spotify state (thread-safe across poller, console, and UI).
void world_get_music(world_music_t *out);
void world_set_music(pet_music_state_t state,
                     const char *track_id,
                     const char *title,
                     const char *artist,
                     uint32_t duration_ms,
                     uint32_t progress_ms,
                     uint32_t color_override,
                     bool manual);
void world_clear_music(bool manual);
bool world_music_is_manual(void);
const char *world_music_state_name(pet_music_state_t state);

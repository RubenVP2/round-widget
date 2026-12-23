#include "world.h"

#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "spotify_parse.h"

static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static int64_t s_time_base_s = -1;   // seconds since midnight at s_time_set_us
static int64_t s_time_set_us;
static volatile pet_weather_t s_weather = WEATHER_CLEAR;
static volatile pet_net_t s_net = NET_NONE;

static world_music_t s_music;
static char s_music_id[SPOTIFY_ID_MAX];
static bool s_music_manual;

static const char *const k_weather[] = {"clear", "rain", "cold", "hot", "storm"};
static const char *const k_net[] = {"none", "up", "down"};
static const char *const k_music[] = {"none", "track", "podcast", "paused"};

static int find(const char *word, const char *const *names, int n)
{
    if (!word) return -1;
    for (int i = 0; i < n; i++) {
        if (strcmp(word, names[i]) == 0) return i;
    }
    return -1;
}

bool world_time(int *hour, int *minute, int *second)
{
    portENTER_CRITICAL(&s_lock);
    const int64_t base = s_time_base_s;
    const int64_t set_us = s_time_set_us;
    portEXIT_CRITICAL(&s_lock);

    if (base < 0) return false;
    const int64_t s = (base + (esp_timer_get_time() - set_us) / 1000000) % 86400;
    if (hour) *hour = (int)(s / 3600);
    if (minute) *minute = (int)(s / 60 % 60);
    if (second) *second = (int)(s % 60);
    return true;
}

bool world_set_time(int hour, int minute, int second)
{
    if (hour < 0 || hour >= 24 || minute < 0 || minute >= 60 || second < 0 || second >= 60) {
        return false;
    }
    const int64_t now_us = esp_timer_get_time();
    const int64_t base = (int64_t)hour * 3600 + minute * 60 + second;
    portENTER_CRITICAL(&s_lock);
    s_time_set_us = now_us;
    s_time_base_s = base;
    portEXIT_CRITICAL(&s_lock);
    return true;
}

bool world_set_weather_name(const char *name)
{
    const int w = find(name, k_weather, (int)(sizeof(k_weather) / sizeof(k_weather[0])));
    if (w < 0) return false;
    s_weather = (pet_weather_t)w;
    return true;
}

bool world_set_net_name(const char *name)
{
    const int n = find(name, k_net, (int)(sizeof(k_net) / sizeof(k_net[0])));
    if (n < 0) return false;
    s_net = (pet_net_t)n;
    return true;
}

const char *world_weather_name(void)
{
    return k_weather[s_weather];
}

const char *world_net_name(void)
{
    return k_net[s_net];
}

const char *world_music_state_name(pet_music_state_t state)
{
    const unsigned idx = (unsigned)state;
    return idx < sizeof(k_music) / sizeof(k_music[0]) ? k_music[idx] : "?";
}

void world_get_music(world_music_t *out)
{
    if (!out) return;
    portENTER_CRITICAL(&s_lock);
    *out = s_music;
    portEXIT_CRITICAL(&s_lock);
}

bool world_music_is_manual(void)
{
    portENTER_CRITICAL(&s_lock);
    const bool m = s_music_manual;
    portEXIT_CRITICAL(&s_lock);
    return m;
}

void world_set_music(pet_music_state_t state,
                     const char *track_id,
                     const char *title,
                     const char *artist,
                     uint32_t duration_ms,
                     uint32_t progress_ms,
                     uint32_t color_override,
                     bool manual)
{
    char norm_title[WORLD_MUSIC_STR_MAX];
    char norm_artist[WORLD_MUSIC_STR_MAX];
    char norm_id[SPOTIFY_ID_MAX];
    spotify_normalize_text(title ? title : "", norm_title, sizeof(norm_title));
    spotify_normalize_text(artist ? artist : "", norm_artist, sizeof(norm_artist));
    snprintf(norm_id, sizeof(norm_id), "%s", track_id ? track_id : "");

    const char *seed = norm_id[0] ? norm_id : (norm_title[0] ? norm_title : "spotify");
    const uint32_t color = color_override ? color_override : spotify_pick_color(seed, state == MUSIC_PODCAST);
    const uint32_t now_ms = (uint32_t)(esp_timer_get_time() / 1000);

    portENTER_CRITICAL(&s_lock);
    if (!manual && s_music_manual) {
        portEXIT_CRITICAL(&s_lock);
        return;
    }
    if (manual) s_music_manual = true;

    bool changed = false;
    if (state == MUSIC_TRACK || state == MUSIC_PODCAST) {
        if (norm_id[0] && s_music_id[0]) {
            changed = (strcmp(norm_id, s_music_id) != 0);
        } else {
            changed = (strcmp(norm_title, s_music.title) != 0) || (strcmp(norm_artist, s_music.artist) != 0);
        }
        if (s_music.seq == 0) changed = true;
    }

    if (changed) s_music.seq++;
    s_music.state = state;
    s_music.color = color;
    s_music.duration_ms = duration_ms;
    s_music.progress_ms = progress_ms;
    s_music.updated_ms = now_ms;
    snprintf(s_music.title, sizeof(s_music.title), "%s", norm_title);
    snprintf(s_music.artist, sizeof(s_music.artist), "%s", norm_artist);
    snprintf(s_music_id, sizeof(s_music_id), "%s", norm_id);
    portEXIT_CRITICAL(&s_lock);
}

void world_clear_music(bool manual)
{
    portENTER_CRITICAL(&s_lock);
    if (!manual && s_music_manual) {
        portEXIT_CRITICAL(&s_lock);
        return;
    }
    if (manual) s_music_manual = false;
    const uint32_t seq = s_music.seq;
    memset(&s_music, 0, sizeof(s_music));
    s_music.state = MUSIC_NONE;
    s_music.seq = seq;
    s_music_id[0] = '\0';
    portEXIT_CRITICAL(&s_lock);
}

void world_get(pet_world_t *out)
{
    int h, m;
    out->minute_of_day = world_time(&h, &m, NULL) ? h * 60 + m : -1;
    out->weather = s_weather;
    out->net = s_net;
    portENTER_CRITICAL(&s_lock);
    out->music = s_music.state;
    out->music_color = s_music.color;
    out->music_seq = s_music.seq;
    portEXIT_CRITICAL(&s_lock);
}

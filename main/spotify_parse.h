// Plain-C streaming JSON parser and text/color helpers for Spotify Web API responses.
// No ESP-IDF or LVGL dependencies, zero heap allocations.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SPOTIFY_ID_MAX     40
#define SPOTIFY_TITLE_MAX  64
#define SPOTIFY_ARTIST_MAX 64

typedef struct {
    bool valid;
    bool is_playing;
    bool is_episode;
    bool is_ad;
    uint32_t progress_ms;
    uint32_t duration_ms;
    char id[SPOTIFY_ID_MAX];
    char title[SPOTIFY_TITLE_MAX];
    char artist[SPOTIFY_ARTIST_MAX];
} spotify_playback_t;

typedef struct {
    char access_token[512];
    char refresh_token[384];
    uint32_t expires_in;
} spotify_token_resp_t;

typedef struct {
    uint8_t type;   // 0 = object, 1 = array
    uint8_t path;   // sp_path_t
} sp_frame_t;

#define SP_MAX_DEPTH 24

typedef struct {
    spotify_playback_t pb;
    char show_name[SPOTIFY_ARTIST_MAX];
    uint8_t artist_count;

    uint8_t state;
    bool error;
    sp_frame_t stack[SP_MAX_DEPTH];
    int depth;
    int overflow_depth;

    uint8_t cur_key;      // sp_key_t for current object field
    char str_buf[192];
    size_t str_len;
    bool str_is_key;
    bool str_capture;
    bool str_escape;
    uint8_t str_u_rem;
    uint16_t str_u_val;
    uint16_t str_hi_surrogate;

    char prim_buf[16];
    size_t prim_len;
} spotify_track_parser_t;

// Fold common UTF-8 Latin/typographic sequences into printable ASCII (0x20..0x7E)
// so built-in LVGL Montserrat fonts render titles cleanly without missing-glyph boxes.
void spotify_normalize_text(const char *src, char *dst, size_t dst_size);

// Deterministic neon-on-black accent colour derived from track/podcast seed.
uint32_t spotify_pick_color(const char *seed, bool is_podcast);

void spotify_track_parse_init(spotify_track_parser_t *p);
void spotify_track_parse_feed(spotify_track_parser_t *p, const char *chunk, size_t len);
bool spotify_track_parse_finish(const spotify_track_parser_t *p, spotify_playback_t *out);

bool spotify_token_parse(const char *json, size_t len, spotify_token_resp_t *out);

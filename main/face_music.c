#include "face_music.h"

#include <stdio.h>
#include <string.h>

#include "audio.h"
#include "spotify.h"
#include "wifi_net.h"
#include "world.h"

#define EQ_BARS 7

static lv_obj_t *s_arc;
static lv_obj_t *s_badge;
static lv_obj_t *s_eq[EQ_BARS];
static lv_obj_t *s_title;
static lv_obj_t *s_artist;
static lv_obj_t *s_time;

static uint32_t s_last_seq = UINT32_MAX;
static pet_music_state_t s_last_state = (pet_music_state_t)-1;
static uint32_t s_last_color = UINT32_MAX;
static int s_last_arc_angle = -1;
static char s_last_badge[24];
static char s_last_title[WORLD_MUSIC_STR_MAX];
static char s_last_artist[WORLD_MUSIC_STR_MAX];
static char s_last_time[32];
static int s_last_eq_h[EQ_BARS];

static void format_mmss(uint32_t ms, char *out, size_t out_sz)
{
    const uint32_t total_s = ms / 1000u;
    const uint32_t m = total_s / 60u;
    const uint32_t s = total_s % 60u;
    snprintf(out, out_sz, "%lu:%02lu", (unsigned long)m, (unsigned long)s);
}

lv_obj_t *face_music_create(void)
{
    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(scr, false);

    // Outer circular progress arc.
    s_arc = lv_arc_create(scr);
    lv_obj_set_size(s_arc, 232, 232);
    lv_obj_center(s_arc);
    lv_arc_set_rotation(s_arc, 270);
    lv_arc_set_bg_angles(s_arc, 0, 360);
    lv_arc_set_angles(s_arc, 0, 0);
    lv_obj_remove_style(s_arc, NULL, LV_PART_KNOB);
    lv_obj_set_clickable(s_arc, false);
    lv_obj_set_style_arc_width(s_arc, 5, LV_PART_MAIN);
    lv_obj_set_style_arc_color(s_arc, lv_color_hex(0x161b24), LV_PART_MAIN);
    lv_obj_set_style_arc_opa(s_arc, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_arc_width(s_arc, 5, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(s_arc, lv_color_hex(0x1db954), LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(s_arc, true, LV_PART_INDICATOR);

    // Top status badge.
    s_badge = lv_label_create(scr);
    lv_obj_set_style_text_font(s_badge, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_badge, lv_color_hex(0x1db954), 0);
    lv_obj_set_style_text_letter_space(s_badge, 2, 0);
    lv_obj_align(s_badge, LV_ALIGN_TOP_MID, 0, 30);
    lv_label_set_text(s_badge, "SPOTIFY");

    // 7 pill equalizer bars centered at y = 54..78.
    const int bar_w = 4;
    const int bar_gap = 7;
    const int total_w = EQ_BARS * bar_w + (EQ_BARS - 1) * bar_gap;
    const int x0 = (240 - total_w) / 2;
    for (int i = 0; i < EQ_BARS; i++) {
        lv_obj_t *bar = lv_obj_create(scr);
        lv_obj_remove_style_all(bar);
        lv_obj_set_style_radius(bar, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(bar, lv_color_hex(0x1db954), 0);
        lv_obj_set_size(bar, bar_w, 4);
        lv_obj_set_pos(bar, x0 + i * (bar_w + bar_gap), 74);
        lv_obj_set_clickable(bar, false);
        lv_obj_set_scrollable(bar, false);
        s_eq[i] = bar;
        s_last_eq_h[i] = 4;
    }

    // Track title.
    s_title = lv_label_create(scr);
    lv_obj_set_width(s_title, 196);
    lv_label_set_long_mode(s_title, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
    lv_obj_set_style_text_font(s_title, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(s_title, lv_color_white(), 0);
    lv_obj_set_style_text_align(s_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(s_title, LV_ALIGN_TOP_MID, 0, 92);
    lv_label_set_text(s_title, "Nothing playing");

    // Artist or show name.
    s_artist = lv_label_create(scr);
    lv_obj_set_width(s_artist, 174);
    lv_label_set_long_mode(s_artist, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
    lv_obj_set_style_text_font(s_artist, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_artist, lv_color_hex(0x9ae6b4), 0);
    lv_obj_set_style_text_align(s_artist, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(s_artist, LV_ALIGN_TOP_MID, 0, 126);
    lv_label_set_text(s_artist, "Spotify");

    // Elapsed / duration or setup hint.
    s_time = lv_label_create(scr);
    lv_obj_set_width(s_time, 160);
    lv_obj_set_style_text_font(s_time, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_time, lv_color_hex(0x8a8fa3), 0);
    lv_obj_set_style_text_align(s_time, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(s_time, LV_ALIGN_TOP_MID, 0, 164);
    lv_label_set_text(s_time, "");

    return scr;
}

void face_music_update(const hearing_t *h, const uint16_t *bands, uint32_t now_ms)
{
    world_music_t m;
    world_get_music(&m);

    const bool playing = (m.state == MUSIC_TRACK || m.state == MUSIC_PODCAST);
    const bool has_item = (m.state != MUSIC_NONE && m.title[0] != '\0');
    const uint32_t accent = m.color ? m.color : 0x1db954;

    // Badge, title, artist, and time text.
    const char *badge = "SPOTIFY";
    const char *title = "Nothing playing";
    const char *artist = "";
    char time_buf[32] = "";

    if (has_item) {
        if (m.state == MUSIC_TRACK) badge = "PLAYING";
        else if (m.state == MUSIC_PODCAST) badge = "PODCAST";
        else badge = "PAUSED";

        title = m.title;
        artist = m.artist[0] ? m.artist : "Spotify";

        if (m.duration_ms > 0) {
            uint32_t prog = m.progress_ms;
            if (playing && now_ms >= m.updated_ms) {
                const uint32_t dt = now_ms - m.updated_ms;
                prog = (prog + dt < m.duration_ms) ? (prog + dt) : m.duration_ms;
            } else if (prog > m.duration_ms) {
                prog = m.duration_ms;
            }
            char cur_s[12], tot_s[12];
            format_mmss(prog, cur_s, sizeof(cur_s));
            format_mmss(m.duration_ms, tot_s, sizeof(tot_s));
            snprintf(time_buf, sizeof(time_buf), "%s / %s", cur_s, tot_s);

            const int angle = (int)((uint64_t)prog * 360u / m.duration_ms);
            if (angle != s_last_arc_angle) {
                s_last_arc_angle = angle;
                lv_arc_set_angles(s_arc, 0, (uint32_t)(angle > 360 ? 360 : angle));
            }
        } else if (s_last_arc_angle != 0) {
            s_last_arc_angle = 0;
            lv_arc_set_angles(s_arc, 0, 0);
        }
    } else {
        wifi_net_status_t wst;
        spotify_status_t sst;
        wifi_net_get_status(&wst);
        spotify_get_status(&sst);

        if (!wst.configured) {
            badge = "SETUP";
            title = "Wi-Fi not set";
            artist = "rw wifi set <ssid>";
        } else if (!wst.connected) {
            badge = "OFFLINE";
            title = "Connecting Wi-Fi";
            artist = wst.ssid[0] ? wst.ssid : "Waiting...";
        } else if (!sst.configured) {
            badge = "SETUP";
            title = "Spotify not linked";
            artist = "rw spotify login";
        } else if (sst.last_http_status >= 400 || sst.last_error[0]) {
            badge = "SPOTIFY";
            title = "Waiting for API";
            artist = sst.last_error[0] ? sst.last_error : "Retrying...";
        } else {
            badge = "IDLE";
            title = "Nothing playing";
            artist = "Play on any device";
        }

        if (s_last_arc_angle != 0) {
            s_last_arc_angle = 0;
            lv_arc_set_angles(s_arc, 0, 0);
        }
    }

    if (accent != s_last_color || m.state != s_last_state) {
        s_last_color = accent;
        s_last_state = m.state;
        const lv_color_t c = lv_color_hex(accent);
        const lv_color_t soft = lv_color_mix(c, lv_color_white(), 150);
        lv_obj_set_style_arc_color(s_arc, c, LV_PART_INDICATOR);
        lv_obj_set_style_text_color(s_badge, c, 0);
        lv_obj_set_style_text_color(s_artist, soft, 0);
        for (int i = 0; i < EQ_BARS; i++) {
            lv_obj_set_style_bg_color(s_eq[i], c, 0);
        }
    }

    if (strcmp(badge, s_last_badge) != 0) {
        snprintf(s_last_badge, sizeof(s_last_badge), "%s", badge);
        lv_label_set_text(s_badge, badge);
    }
    if (m.seq != s_last_seq || strcmp(title, s_last_title) != 0) {
        s_last_seq = m.seq;
        snprintf(s_last_title, sizeof(s_last_title), "%s", title);
        lv_label_set_text(s_title, title);
    }
    if (strcmp(artist, s_last_artist) != 0) {
        snprintf(s_last_artist, sizeof(s_last_artist), "%s", artist);
        lv_label_set_text(s_artist, artist);
    }
    if (strcmp(time_buf, s_last_time) != 0) {
        snprintf(s_last_time, sizeof(s_last_time), "%s", time_buf);
        lv_label_set_text(s_time, time_buf);
    }

    // Equalizer bars: real mic bands when room is audible, smooth groove when playing on headphones.
    const bool use_mic = (h && bands && h->level > 120);
    for (int i = 0; i < EQ_BARS; i++) {
        int height = 4;
        if (use_mic) {
            const int band_idx = 2 + i * 3;
            height = 4 + (int)bands[band_idx < AUDIO_BANDS ? band_idx : AUDIO_BANDS - 1] * 20 / AUDIO_MAX;
        } else if (playing) {
            const int speed = m.state == MUSIC_PODCAST ? 1500 : 850;
            const int phase = (int)((now_ms * 360 / (uint32_t)speed + (uint32_t)(i * 53)) % 360);
            const int s = (lv_trigo_sin((int16_t)phase) + 32768) >> 1;  // 0..32768
            const int max_h = (m.state == MUSIC_PODCAST) ? 12 : 20;
            height = 4 + (s * max_h >> 15);
        }
        if (height != s_last_eq_h[i]) {
            s_last_eq_h[i] = height;
            lv_obj_set_height(s_eq[i], height);
            lv_obj_set_y(s_eq[i], 78 - height);
        }
    }
}

#include "console.h"

#include <ctype.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "audio.h"
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "leds.h"
#include "nvs.h"
#include "spotify.h"
#include "wifi_net.h"
#include "world.h"

static const char *TAG = "console";

#define NVS_NAMESPACE     "rw_audio"
#define CONSOLE_LINE_MAX  512
#define STRIP_MAX_BYTES   960    // 2 rows * 240 px * 2 bytes = 960 bytes -> 1280 base64 chars

static SemaphoreHandle_t s_tx_mutex;
static volatile int s_audio_stream_hz = 0;
static uint32_t s_last_aud_ms = 0;

// ---------- atomic serial output ----------

static int locked_vprintf(const char *fmt, va_list args)
{
    if (!s_tx_mutex) return vprintf(fmt, args);
    const bool locked = xSemaphoreTake(s_tx_mutex, pdMS_TO_TICKS(200)) == pdTRUE;
    const int ret = vprintf(fmt, args);
    fflush(stdout);
    if (locked) xSemaphoreGive(s_tx_mutex);
    return ret;
}

static bool proto_write_raw(const char *data, size_t len)
{
    if (!data || len == 0) return true;
    if (!s_tx_mutex) return false;
    if (xSemaphoreTake(s_tx_mutex, pdMS_TO_TICKS(500)) != pdTRUE) return false;
    fflush(stdout);

    size_t sent = 0;
    int stalls = 0;
    while (sent < len) {
        const int n = usb_serial_jtag_write_bytes(data + sent, len - sent, pdMS_TO_TICKS(100));
        if (n > 0) {
            sent += (size_t)n;
            stalls = 0;
        } else if (++stalls >= 5) {
            break;
        }
    }
    xSemaphoreGive(s_tx_mutex);
    return sent == len;
}

static bool proto_printf(const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    const int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n <= 0) return false;
    const size_t len = (size_t)n < sizeof(buf) ? (size_t)n : sizeof(buf) - 1;
    return proto_write_raw(buf, len);
}

static void send_ok(const char *id, const char *json_body)
{
    if (id && *id) proto_printf("@OK %s %s\n", id, json_body);
    else proto_printf("@OK %s\n", json_body);
}

static void send_err(const char *id, const char *code, const char *msg)
{
    if (id && *id) proto_printf("@ERR %s {\"code\":\"%s\",\"msg\":\"%s\"}\n", id, code, msg);
    else proto_printf("@ERR {\"code\":\"%s\",\"msg\":\"%s\"}\n", code, msg);
}

// ---------- audio config table & NVS ----------

typedef struct {
    const char *name;
    const char *nvs_key;
    size_t offset;
} cfg_field_t;

static const cfg_field_t k_cfg_fields[] = {
    {"quiet",           "quiet",        offsetof(ui_audio_cfg_t, hear.quiet)},
    {"onset_level",     "onset_lvl",    offsetof(ui_audio_cfg_t, hear.onset_level)},
    {"onset_jump",      "onset_jump",   offsetof(ui_audio_cfg_t, hear.onset_jump)},
    {"onset_gap_ms",    "onset_gap",    offsetof(ui_audio_cfg_t, hear.onset_gap_ms)},
    {"knock_bands",     "knock_bands",  offsetof(ui_audio_cfg_t, hear.knock_bands)},
    {"knock_band_min",  "knock_min",    offsetof(ui_audio_cfg_t, hear.knock_band_min)},
    {"whistle_tonal",   "whistle_ton",  offsetof(ui_audio_cfg_t, hear.whistle_tonal)},
    {"whistle_level",   "whistle_lvl",  offsetof(ui_audio_cfg_t, hear.whistle_level)},
    {"whistle_lo_hz",   "whistle_lo",   offsetof(ui_audio_cfg_t, hear.whistle_lo_hz)},
    {"whistle_hi_hz",   "whistle_hi",   offsetof(ui_audio_cfg_t, hear.whistle_hi_hz)},
    {"voice_mod_pct",   "voice_mod",    offsetof(ui_audio_cfg_t, hear.voice_mod_pct)},
    {"voice_cent_lo",   "voice_clo",    offsetof(ui_audio_cfg_t, hear.voice_cent_lo)},
    {"voice_cent_hi",   "voice_chi",    offsetof(ui_audio_cfg_t, hear.voice_cent_hi)},
    {"beat_window_ms",  "beat_win",     offsetof(ui_audio_cfg_t, hear.beat_window_ms)},
    {"beat_min",        "beat_min",     offsetof(ui_audio_cfg_t, hear.beat_min)},
    {"dance_onsets",    "dance_onsets", offsetof(ui_audio_cfg_t, dance_onsets)},
    {"dance_window_ms", "dance_win",    offsetof(ui_audio_cfg_t, dance_window_ms)},
    {"dance_min_avg",   "dance_avg",    offsetof(ui_audio_cfg_t, dance_min_avg)},
};

#define CFG_FIELD_COUNT ((int)(sizeof(k_cfg_fields) / sizeof(k_cfg_fields[0])))

static uint16_t *cfg_ptr(ui_audio_cfg_t *cfg, int idx)
{
    return (uint16_t *)((uint8_t *)cfg + k_cfg_fields[idx].offset);
}

static const uint16_t *cfg_cptr(const ui_audio_cfg_t *cfg, int idx)
{
    return (const uint16_t *)((const uint8_t *)cfg + k_cfg_fields[idx].offset);
}

static int find_cfg_field(const char *key)
{
    if (!key) return -1;
    for (int i = 0; i < CFG_FIELD_COUNT; i++) {
        if (strcmp(key, k_cfg_fields[i].name) == 0 || strcmp(key, k_cfg_fields[i].nvs_key) == 0) {
            return i;
        }
    }
    return -1;
}

void console_load_audio_cfg(ui_audio_cfg_t *cfg)
{
    if (!cfg) return;
    ui_audio_cfg_defaults(cfg);
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &h) != ESP_OK) return;
    for (int i = 0; i < CFG_FIELD_COUNT; i++) {
        uint16_t val = 0;
        if (nvs_get_u16(h, k_cfg_fields[i].nvs_key, &val) == ESP_OK) {
            *cfg_ptr(cfg, i) = val;
        }
    }
    nvs_close(h);
}

esp_err_t console_save_audio_cfg(const ui_audio_cfg_t *cfg)
{
    if (!cfg) return ESP_ERR_INVALID_ARG;
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h);
    if (err != ESP_OK) return err;
    for (int i = 0; i < CFG_FIELD_COUNT; i++) {
        err = nvs_set_u16(h, k_cfg_fields[i].nvs_key, *cfg_cptr(cfg, i));
        if (err != ESP_OK) {
            nvs_close(h);
            return err;
        }
    }
    err = nvs_commit(h);
    nvs_close(h);
    return err;
}

esp_err_t console_reset_audio_cfg(ui_audio_cfg_t *cfg)
{
    if (cfg) ui_audio_cfg_defaults(cfg);
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h);
    if (err == ESP_ERR_NVS_NOT_FOUND) return ESP_OK;
    if (err != ESP_OK) return err;
    err = nvs_erase_all(h);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    return err;
}

static void send_audio_cfg_ok(const char *id, const ui_audio_cfg_t *cfg)
{
    char json[512];
    int pos = 0;
    pos += snprintf(json + pos, sizeof(json) - (size_t)pos, "{");
    for (int i = 0; i < CFG_FIELD_COUNT && pos < (int)sizeof(json) - 2; i++) {
        pos += snprintf(json + pos, sizeof(json) - (size_t)pos, "%s\"%s\":%u",
                        i == 0 ? "" : ",", k_cfg_fields[i].name, (unsigned)*cfg_cptr(cfg, i));
    }
    snprintf(json + pos, sizeof(json) - (size_t)pos, "}");
    send_ok(id, json);
}

// ---------- events & live audio stream ----------

void console_emit_mood_event(const char *from, const char *to)
{
    if (!s_tx_mutex) return;
    const uint32_t t = (uint32_t)(esp_timer_get_time() / 1000);
    proto_printf("@EVT {\"t\":%lu,\"type\":\"mood\",\"from\":\"%s\",\"to\":\"%s\"}\n",
                 (unsigned long)t, from ? from : "?", to ? to : "?");
}

void console_emit_scene_event(const char *name)
{
    if (!s_tx_mutex) return;
    const uint32_t t = (uint32_t)(esp_timer_get_time() / 1000);
    proto_printf("@EVT {\"t\":%lu,\"type\":\"scene\",\"name\":\"%s\"}\n",
                 (unsigned long)t, name ? name : "?");
}

static void format_bands_csv(char *dst, size_t dst_sz, const uint16_t *bands)
{
    int pos = 0;
    for (int b = 0; b < AUDIO_BANDS && pos < (int)dst_sz - 1; b++) {
        pos += snprintf(dst + pos, dst_sz - (size_t)pos, "%s%u", b == 0 ? "" : ",", (unsigned)bands[b]);
    }
}

void console_on_audio_frame(uint32_t now_ms, const hearing_t *h, const audio_frame_t *frame)
{
    const int hz = s_audio_stream_hz;
    if (hz <= 0 || !h || !frame) return;
    const uint32_t period = (uint32_t)(1000 / hz);
    if (now_ms - s_last_aud_ms < period) return;
    s_last_aud_ms = now_ms;

    char bands_csv[140];
    format_bands_csv(bands_csv, sizeof(bands_csv), frame->bands);
    proto_printf("@AUD t=%lu lvl=%d avg=%d cls=%s pitch=%d cent=%d ton=%d ang=%d glow=%d b=%s\n",
                 (unsigned long)now_ms, h->level, h->avg, hear_kind_name(h->kind),
                 frame->pitch_hz, h->centroid, frame->tonal, h->angle, h->glow, bands_csv);
}

// ---------- screenshot strip encoder ----------

typedef struct {
    int chunks;
} screen_cap_ctx_t;

static uint16_t crc16_ccitt(const uint8_t *data, size_t len)
{
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < len; i++) {
        crc ^= (uint16_t)data[i] << 8;
        for (int b = 0; b < 8; b++) {
            crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021) : (uint16_t)(crc << 1);
        }
    }
    return crc;
}

static size_t b64_encode(const uint8_t *in, size_t len, char *out)
{
    static const char tbl[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t j = 0;
    for (size_t i = 0; i < len; i += 3) {
        const uint32_t a = in[i];
        const uint32_t b = (i + 1 < len) ? in[i + 1] : 0;
        const uint32_t c = (i + 2 < len) ? in[i + 2] : 0;
        const uint32_t triple = (a << 16) | (b << 8) | c;
        out[j++] = tbl[(triple >> 18) & 0x3f];
        out[j++] = tbl[(triple >> 12) & 0x3f];
        out[j++] = (i + 1 < len) ? tbl[(triple >> 6) & 0x3f] : '=';
        out[j++] = (i + 2 < len) ? tbl[triple & 0x3f] : '=';
    }
    out[j] = '\0';
    return j;
}

static bool send_screen_strip(int x, int y, int w, int h, const uint16_t *pixels, void *ctx)
{
    static char s_strip_line[1440];
    screen_cap_ctx_t *cap = (screen_cap_ctx_t *)ctx;
    if (w <= 0 || h <= 0 || !pixels) return false;

    const int row_bytes = w * (int)sizeof(uint16_t);
    int max_rows = STRIP_MAX_BYTES / row_bytes;
    if (max_rows < 1) max_rows = 1;

    const uint8_t *raw = (const uint8_t *)pixels;
    int row = 0;
    while (row < h) {
        const int rows = (h - row) < max_rows ? (h - row) : max_rows;
        const size_t chunk_len = (size_t)(rows * row_bytes);
        const uint8_t *chunk = raw + (size_t)row * (size_t)row_bytes;
        const uint16_t crc = crc16_ccitt(chunk, chunk_len);
        const int hdr = snprintf(s_strip_line, sizeof(s_strip_line),
                                 "@SCR_STRIP x=%d y=%d w=%d h=%d crc=%04x d=",
                                 x, y + row, w, rows, (unsigned)crc);
        if (hdr < 0 || (size_t)hdr + ((chunk_len + 2) / 3) * 4 + 2 >= sizeof(s_strip_line)) {
            return false;
        }
        const size_t b64_len = b64_encode(chunk, chunk_len, s_strip_line + hdr);
        s_strip_line[hdr + (int)b64_len] = '\n';
        if (!proto_write_raw(s_strip_line, (size_t)hdr + b64_len + 1)) {
            return false;
        }
        cap->chunks++;
        if ((cap->chunks & 7) == 0) vTaskDelay(1);
        row += rows;
    }
    return true;
}

// ---------- command helpers ----------

static bool parse_int(const char *s, int lo, int hi, int *out)
{
    if (!s || !*s) return false;
    char *end = NULL;
    const long v = strtol(s, &end, 10);
    if (end == s || *end != '\0' || v < lo || v > hi) return false;
    *out = (int)v;
    return true;
}

static bool parse_hex_rgb(const char *s, uint32_t *out)
{
    if (!s) return false;
    if (s[0] == '#') s++;
    if (strlen(s) != 6) return false;
    for (int i = 0; i < 6; i++) {
        if (!isxdigit((unsigned char)s[i])) return false;
    }
    *out = (uint32_t)strtoul(s, NULL, 16) & 0xffffffu;
    return true;
}

static char *next_arg(char **cursor)
{
    if (!cursor || !*cursor) return NULL;
    char *p = *cursor;
    while (*p == ' ' || *p == '\t') p++;
    if (!*p) {
        *cursor = p;
        return NULL;
    }
    if (*p == '"') {
        p++;
        char *start = p;
        char *dst = p;
        while (*p && *p != '"') {
            if (*p == '\\' && p[1]) {
                p++;
            }
            *dst++ = *p++;
        }
        if (*p == '"') p++;
        *dst = '\0';
        *cursor = p;
        return start;
    }
    char *start = p;
    while (*p && *p != ' ' && *p != '\t') p++;
    if (*p) *p++ = '\0';
    *cursor = p;
    return start;
}

static void json_escape(const char *src, char *dst, size_t dst_size)
{
    if (!dst || dst_size == 0) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    size_t pos = 0;
    for (const unsigned char *s = (const unsigned char *)src; *s && pos + 2 < dst_size; s++) {
        const unsigned char c = *s;
        if (c == '"' || c == '\\') {
            if (pos + 3 >= dst_size) break;
            dst[pos++] = '\\';
            dst[pos++] = (char)c;
        } else if (c >= 0x20 && c <= 0x7E) {
            dst[pos++] = (char)c;
        }
    }
    dst[pos] = '\0';
}

static void print_help(const char *id)
{
    printf("commands (optional @id prefix):\n"
           "  help | ping | status\n"
           "  time HH:MM[:SS]\n"
           "  weather clear|rain|cold|hot|storm\n"
           "  net none|up|down\n"
           "  wifi status | set <ssid> [password] | clear\n"
           "  spotify status | auth <client_id> <refresh_token> | poll | clear\n"
           "  music status | play <track|podcast> <title> <artist> [dur_s] [prog_s] [#RRGGBB] | pause | off\n"
           "  sneeze | yawn | clock | sleep | wink | scene <name>\n"
           "  face [next|prev|<name>|<index>]\n"
           "  btn click|double|hold [ms]|hold_start|hold_end|long\n"
           "  audio snap | stream on [hz]|off | cfg get|set <k> <v>...|save|reset\n"
           "  led auto|off|<#RRGGBB>|<r> <g> <b>\n"
           "  sfx chirp|vibrato|noise|purr|beep|chime [...]\n"
           "  screen [dump]\n");
    fflush(stdout);
    send_ok(id, "{\"ok\":true}");
}

static void cmd_status(const char *id)
{
    ui_status_t st;
    if (!display_lock()) {
        send_err(id, "busy", "display lock failed");
        return;
    }
    ui_get_status(&st);
    display_unlock();

    int h = 0, m = 0, s = 0;
    char time_str[16];
    if (world_time(&h, &m, &s)) snprintf(time_str, sizeof(time_str), "\"%02d:%02d:%02d\"", h, m, s);
    else snprintf(time_str, sizeof(time_str), "null");

    bool led_ov = false;
    uint32_t led_rgb = 0;
    leds_get_state(&led_ov, &led_rgb);

    world_music_t mus;
    world_get_music(&mus);

    proto_printf("@OK %s%s{\"face\":\"%s\",\"face_index\":%d,\"mood\":\"%s\",\"act\":\"%s\","
                 "\"time\":%s,\"weather\":\"%s\",\"net\":\"%s\",\"music\":\"%s\","
                 "\"led_override\":%s,\"led_rgb\":\"#%06lx\","
                 "\"level\":%d,\"avg\":%d,\"kind\":\"%s\",\"centroid\":%d,\"tonal\":%d,"
                 "\"pitch_hz\":%d,\"angle\":%d,\"glow\":%d,\"heap\":%lu,\"uptime_ms\":%lu}\n",
                 id ? id : "", (id && *id) ? " " : "",
                 st.face_name, st.face_index, st.mood, st.act,
                 time_str, world_weather_name(), world_net_name(), world_music_state_name(mus.state),
                 led_ov ? "true" : "false", (unsigned long)led_rgb,
                 st.level, st.avg, st.sound_kind, st.centroid, st.tonal,
                 st.pitch_hz, st.angle, st.glow,
                 (unsigned long)st.heap_free, (unsigned long)st.uptime_ms);
}

static void cmd_audio(const char *id, char *saveptr)
{
    char *sub = strtok_r(NULL, " \t", &saveptr);
    if (!sub || strcmp(sub, "snap") == 0) {
        ui_status_t st;
        if (!display_lock()) {
            send_err(id, "busy", "display lock failed");
            return;
        }
        ui_get_status(&st);
        display_unlock();

        char bands[160];
        format_bands_csv(bands, sizeof(bands), st.bands);
        proto_printf("@OK %s%s{\"t\":%lu,\"level\":%d,\"avg\":%d,\"kind\":\"%s\","
                     "\"pitch_hz\":%d,\"centroid\":%d,\"tonal\":%d,\"angle\":%d,\"glow\":%d,"
                     "\"bands\":[%s]}\n",
                     id ? id : "", (id && *id) ? " " : "",
                     (unsigned long)st.uptime_ms, st.level, st.avg, st.sound_kind,
                     st.pitch_hz, st.centroid, st.tonal, st.angle, st.glow, bands);
        return;
    }

    if (strcmp(sub, "stream") == 0) {
        char *mode = strtok_r(NULL, " \t", &saveptr);
        if (!mode) {
            proto_printf("@OK %s%s{\"stream\":%s,\"hz\":%d}\n",
                         id ? id : "", (id && *id) ? " " : "",
                         s_audio_stream_hz > 0 ? "true" : "false", s_audio_stream_hz);
            return;
        }
        if (strcmp(mode, "off") == 0) {
            s_audio_stream_hz = 0;
            send_ok(id, "{\"stream\":false,\"hz\":0}");
            return;
        }
        if (strcmp(mode, "on") == 0) {
            int hz = 10;
            char *hz_arg = strtok_r(NULL, " \t", &saveptr);
            if (hz_arg && !parse_int(hz_arg, 1, 25, &hz)) {
                send_err(id, "bad_arg", "hz must be 1..25");
                return;
            }
            s_audio_stream_hz = hz;
            s_last_aud_ms = 0;
            char body[48];
            snprintf(body, sizeof(body), "{\"stream\":true,\"hz\":%d}", hz);
            send_ok(id, body);
            return;
        }
        send_err(id, "bad_arg", "usage: audio stream on [hz]|off");
        return;
    }

    if (strcmp(sub, "cfg") == 0) {
        char *op = strtok_r(NULL, " \t", &saveptr);
        if (!op || strcmp(op, "get") == 0) {
            ui_audio_cfg_t cfg;
            if (!display_lock()) {
                send_err(id, "busy", "display lock failed");
                return;
            }
            ui_get_audio_cfg(&cfg);
            display_unlock();
            send_audio_cfg_ok(id, &cfg);
            return;
        }
        if (strcmp(op, "set") == 0) {
            ui_audio_cfg_t cfg;
            if (!display_lock()) {
                send_err(id, "busy", "display lock failed");
                return;
            }
            ui_get_audio_cfg(&cfg);
            int applied = 0;
            for (;;) {
                char *k = strtok_r(NULL, " \t", &saveptr);
                if (!k) break;
                char *v = strtok_r(NULL, " \t", &saveptr);
                if (!v) {
                    display_unlock();
                    send_err(id, "bad_arg", "missing value for key");
                    return;
                }
                const int idx = find_cfg_field(k);
                int val = 0;
                if (idx < 0 || !parse_int(v, 0, 65535, &val)) {
                    display_unlock();
                    send_err(id, "bad_arg", "unknown key or invalid integer");
                    return;
                }
                *cfg_ptr(&cfg, idx) = (uint16_t)val;
                applied++;
            }
            if (applied == 0) {
                display_unlock();
                send_err(id, "bad_arg", "usage: audio cfg set <key> <val>...");
                return;
            }
            ui_set_audio_cfg(&cfg);
            ui_get_audio_cfg(&cfg);
            display_unlock();
            send_audio_cfg_ok(id, &cfg);
            return;
        }
        if (strcmp(op, "save") == 0) {
            ui_audio_cfg_t cfg;
            if (!display_lock()) {
                send_err(id, "busy", "display lock failed");
                return;
            }
            ui_get_audio_cfg(&cfg);
            display_unlock();
            if (console_save_audio_cfg(&cfg) != ESP_OK) {
                send_err(id, "nvs_error", "failed to save audio config to NVS");
                return;
            }
            send_ok(id, "{\"saved\":true}");
            return;
        }
        if (strcmp(op, "reset") == 0) {
            ui_audio_cfg_t cfg;
            if (console_reset_audio_cfg(&cfg) != ESP_OK) {
                send_err(id, "nvs_error", "failed to reset NVS audio config");
                return;
            }
            if (!display_lock()) {
                send_err(id, "busy", "display lock failed");
                return;
            }
            ui_set_audio_cfg(&cfg);
            ui_get_audio_cfg(&cfg);
            display_unlock();
            send_audio_cfg_ok(id, &cfg);
            return;
        }
        send_err(id, "bad_arg", "usage: audio cfg get|set|save|reset");
        return;
    }

    send_err(id, "bad_arg", "usage: audio snap|stream|cfg");
}

static void cmd_led(const char *id, char *saveptr)
{
    char *a1 = strtok_r(NULL, " \t", &saveptr);
    if (!a1) {
        bool ov = false;
        uint32_t rgb = 0;
        leds_get_state(&ov, &rgb);
        char body[64];
        snprintf(body, sizeof(body), "{\"override\":%s,\"rgb\":\"#%06lx\"}",
                 ov ? "true" : "false", (unsigned long)rgb);
        send_ok(id, body);
        return;
    }
    if (strcmp(a1, "auto") == 0) {
        leds_set_override(false, 0);
        send_ok(id, "{\"override\":false,\"rgb\":\"#000000\"}");
        return;
    }
    if (strcmp(a1, "off") == 0) {
        leds_set_override(true, 0);
        send_ok(id, "{\"override\":true,\"rgb\":\"#000000\"}");
        return;
    }

    uint32_t rgb = 0;
    if (parse_hex_rgb(a1, &rgb)) {
        leds_set_override(true, rgb);
    } else {
        char *a2 = strtok_r(NULL, " \t", &saveptr);
        char *a3 = strtok_r(NULL, " \t", &saveptr);
        int r = 0, g = 0, b = 0;
        if (!parse_int(a1, 0, 255, &r) || !parse_int(a2, 0, 255, &g) || !parse_int(a3, 0, 255, &b)) {
            send_err(id, "bad_arg", "usage: led auto|off|#RRGGBB|<r> <g> <b>");
            return;
        }
        rgb = ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
        leds_set_override(true, rgb);
    }
    char body[64];
    snprintf(body, sizeof(body), "{\"override\":true,\"rgb\":\"#%06lx\"}", (unsigned long)rgb);
    send_ok(id, body);
}

static void cmd_sfx(const char *id, char *saveptr)
{
    char *kind = strtok_r(NULL, " \t", &saveptr);
    if (!kind) {
        send_err(id, "bad_arg", "usage: sfx chirp|vibrato|noise|purr|beep|chime [...]");
        return;
    }

    char *a1 = strtok_r(NULL, " \t", &saveptr);
    char *a2 = strtok_r(NULL, " \t", &saveptr);
    char *a3 = strtok_r(NULL, " \t", &saveptr);

    if (strcmp(kind, "chirp") == 0) {
        int f0 = 900, f1 = 1600, ms = 120;
        if ((a1 && !parse_int(a1, 80, 6000, &f0)) ||
            (a2 && !parse_int(a2, 80, 6000, &f1)) ||
            (a3 && !parse_int(a3, 20, 3000, &ms))) {
            send_err(id, "bad_arg", "usage: sfx chirp [f0] [f1] [ms]");
            return;
        }
        audio_chirp(f0, f1, ms);
        send_ok(id, "{\"sfx\":\"chirp\"}");
        return;
    }
    if (strcmp(kind, "vibrato") == 0) {
        int f0 = 720, f1 = 330, ms = 780;
        if ((a1 && !parse_int(a1, 80, 6000, &f0)) ||
            (a2 && !parse_int(a2, 80, 6000, &f1)) ||
            (a3 && !parse_int(a3, 20, 3000, &ms))) {
            send_err(id, "bad_arg", "usage: sfx vibrato [f0] [f1] [ms]");
            return;
        }
        audio_vibrato(f0, f1, ms);
        send_ok(id, "{\"sfx\":\"vibrato\"}");
        return;
    }
    if (strcmp(kind, "noise") == 0) {
        int hz = 2600, ms = 150;
        if ((a1 && !parse_int(a1, 150, 6000, &hz)) ||
            (a2 && !parse_int(a2, 20, 3000, &ms))) {
            send_err(id, "bad_arg", "usage: sfx noise [hz] [ms]");
            return;
        }
        audio_noise(hz, ms);
        send_ok(id, "{\"sfx\":\"noise\"}");
        return;
    }
    if (strcmp(kind, "beep") == 0) {
        int hz = 1047, ms = 120;
        if ((a1 && !parse_int(a1, 80, 6000, &hz)) ||
            (a2 && !parse_int(a2, 20, 3000, &ms))) {
            send_err(id, "bad_arg", "usage: sfx beep [hz] [ms]");
            return;
        }
        audio_beep(hz, ms);
        send_ok(id, "{\"sfx\":\"beep\"}");
        return;
    }
    if (strcmp(kind, "purr") == 0) {
        if (a1 && strcmp(a1, "on") == 0) {
            audio_purr(true);
            send_ok(id, "{\"sfx\":\"purr\",\"on\":true}");
            return;
        }
        if (a1 && strcmp(a1, "off") == 0) {
            audio_purr(false);
            send_ok(id, "{\"sfx\":\"purr\",\"on\":false}");
            return;
        }
        int ms = 600;
        if (a1 && !parse_int(a1, 50, 5000, &ms)) {
            send_err(id, "bad_arg", "usage: sfx purr [on|off|ms]");
            return;
        }
        audio_purr(true);
        vTaskDelay(pdMS_TO_TICKS(ms));
        audio_purr(false);
        send_ok(id, "{\"sfx\":\"purr\"}");
        return;
    }
    if (strcmp(kind, "chime") == 0) {
        audio_chime();
        send_ok(id, "{\"sfx\":\"chime\"}");
        return;
    }

    send_err(id, "bad_arg", "unknown sfx");
}

static void cmd_screen(const char *id)
{
    proto_printf("@SCR_BEGIN %s%s{\"w\":240,\"h\":240,\"fmt\":\"rgb565le\"}\n",
                 id ? id : "", (id && *id) ? " " : "");

    const int64_t t0 = esp_timer_get_time();
    screen_cap_ctx_t cap = {.chunks = 0};
    const bool ok = ui_request_screenshot(send_screen_strip, &cap, 5000);
    const int ms = (int)((esp_timer_get_time() - t0) / 1000);

    if (!ok) {
        send_err(id, "capture_failed", "screen capture aborted or timed out");
        return;
    }
    proto_printf("@SCR_END %s%s{\"strips\":%d,\"ms\":%d}\n",
                 id ? id : "", (id && *id) ? " " : "", cap.chunks, ms);
    char body[64];
    snprintf(body, sizeof(body), "{\"w\":240,\"h\":240,\"strips\":%d,\"ms\":%d}", cap.chunks, ms);
    send_ok(id, body);
}

static void cmd_wifi(const char *id, char *saveptr)
{
    char *sub = next_arg(&saveptr);
    if (!sub || strcmp(sub, "status") == 0) {
        wifi_net_status_t st;
        wifi_net_get_status(&st);
        char ssid_esc[96];
        json_escape(st.ssid, ssid_esc, sizeof(ssid_esc));
        proto_printf("@OK %s%s{\"configured\":%s,\"connected\":%s,\"ssid\":\"%s\",\"ip\":\"%s\",\"rssi\":%d}\n",
                     id ? id : "", (id && *id) ? " " : "",
                     st.configured ? "true" : "false",
                     st.connected ? "true" : "false",
                     ssid_esc, st.ip, (int)st.rssi);
        return;
    }
    if (strcmp(sub, "set") == 0) {
        char *ssid = next_arg(&saveptr);
        char *pass = next_arg(&saveptr);
        if (!ssid || !ssid[0]) {
            send_err(id, "bad_arg", "usage: wifi set <ssid> [password]");
            return;
        }
        const esp_err_t err = wifi_net_set_creds(ssid, pass ? pass : "");
        if (err != ESP_OK) {
            send_err(id, "wifi_error", "invalid credentials or NVS failure");
            return;
        }
        char ssid_esc[96];
        json_escape(ssid, ssid_esc, sizeof(ssid_esc));
        char body[144];
        snprintf(body, sizeof(body), "{\"configured\":true,\"ssid\":\"%s\"}", ssid_esc);
        send_ok(id, body);
        return;
    }
    if (strcmp(sub, "clear") == 0) {
        wifi_net_clear_creds();
        send_ok(id, "{\"configured\":false}");
        return;
    }
    send_err(id, "bad_arg", "usage: wifi status|set <ssid> [password]|clear");
}

static void cmd_spotify(const char *id, char *saveptr)
{
    char *sub = next_arg(&saveptr);
    if (!sub || strcmp(sub, "status") == 0) {
        spotify_status_t st;
        spotify_get_status(&st);
        char cid_esc[96], err_esc[96];
        json_escape(st.client_id, cid_esc, sizeof(cid_esc));
        json_escape(st.last_error, err_esc, sizeof(err_esc));
        proto_printf("@OK %s%s{\"configured\":%s,\"has_token\":%s,\"client_id\":\"%s\","
                     "\"last_http_status\":%d,\"polls_ok\":%lu,\"last_error\":\"%s\"}\n",
                     id ? id : "", (id && *id) ? " " : "",
                     st.configured ? "true" : "false",
                     st.has_token ? "true" : "false",
                     cid_esc, st.last_http_status, (unsigned long)st.polls_ok, err_esc);
        return;
    }
    if (strcmp(sub, "auth") == 0) {
        char *cid = next_arg(&saveptr);
        char *rtok = next_arg(&saveptr);
        if (!cid || !cid[0] || !rtok || !rtok[0]) {
            send_err(id, "bad_arg", "usage: spotify auth <client_id> <refresh_token>");
            return;
        }
        if (spotify_set_auth(cid, rtok) != ESP_OK) {
            send_err(id, "spotify_error", "invalid auth or NVS failure");
            return;
        }
        char cid_esc[96];
        json_escape(cid, cid_esc, sizeof(cid_esc));
        char body[144];
        snprintf(body, sizeof(body), "{\"configured\":true,\"client_id\":\"%s\"}", cid_esc);
        send_ok(id, body);
        return;
    }
    if (strcmp(sub, "poll") == 0) {
        spotify_trigger_poll();
        send_ok(id, "{\"polling\":true}");
        return;
    }
    if (strcmp(sub, "clear") == 0) {
        spotify_clear_auth();
        send_ok(id, "{\"configured\":false}");
        return;
    }
    send_err(id, "bad_arg", "usage: spotify status|auth <client_id> <refresh_token>|poll|clear");
}

static void cmd_music(const char *id, char *saveptr)
{
    char *sub = next_arg(&saveptr);
    if (!sub || strcmp(sub, "status") == 0) {
        world_music_t m;
        world_get_music(&m);
        char title_esc[140], artist_esc[140];
        json_escape(m.title, title_esc, sizeof(title_esc));
        json_escape(m.artist, artist_esc, sizeof(artist_esc));
        proto_printf("@OK %s%s{\"state\":\"%s\",\"seq\":%lu,\"color\":\"#%06lx\","
                     "\"title\":\"%s\",\"artist\":\"%s\","
                     "\"duration_ms\":%lu,\"progress_ms\":%lu,\"manual\":%s}\n",
                     id ? id : "", (id && *id) ? " " : "",
                     world_music_state_name(m.state), (unsigned long)m.seq, (unsigned long)m.color,
                     title_esc, artist_esc,
                     (unsigned long)m.duration_ms, (unsigned long)m.progress_ms,
                     world_music_is_manual() ? "true" : "false");
        return;
    }
    if (strcmp(sub, "play") == 0) {
        char *kind = next_arg(&saveptr);
        char *title = next_arg(&saveptr);
        char *artist = next_arg(&saveptr);
        if (!kind || !title || !artist) {
            send_err(id, "bad_arg", "usage: music play <track|podcast> <title> <artist> [dur_s] [prog_s] [#RRGGBB]");
            return;
        }
        pet_music_state_t st;
        if (strcmp(kind, "track") == 0) st = MUSIC_TRACK;
        else if (strcmp(kind, "podcast") == 0) st = MUSIC_PODCAST;
        else {
            send_err(id, "bad_arg", "kind must be track or podcast");
            return;
        }
        int dur_s = 180;
        int prog_s = 0;
        uint32_t color = 0;
        char *a4 = next_arg(&saveptr);
        char *a5 = next_arg(&saveptr);
        char *a6 = next_arg(&saveptr);
        if (a4) {
            if (a4[0] == '#') {
                if (!parse_hex_rgb(a4, &color)) {
                    send_err(id, "bad_arg", "invalid #RRGGBB color");
                    return;
                }
            } else if (!parse_int(a4, 0, 86400, &dur_s)) {
                send_err(id, "bad_arg", "invalid duration_s");
                return;
            }
        }
        if (a5) {
            if (a5[0] == '#') {
                if (!parse_hex_rgb(a5, &color)) {
                    send_err(id, "bad_arg", "invalid #RRGGBB color");
                    return;
                }
            } else if (!parse_int(a5, 0, 86400, &prog_s)) {
                send_err(id, "bad_arg", "invalid progress_s");
                return;
            }
        }
        if (a6 && !parse_hex_rgb(a6, &color)) {
            send_err(id, "bad_arg", "invalid #RRGGBB color");
            return;
        }
        world_set_music(st, "", title, artist, (uint32_t)dur_s * 1000u, (uint32_t)prog_s * 1000u, color, true);
        world_music_t m;
        world_get_music(&m);
        char title_esc[140], artist_esc[140];
        json_escape(m.title, title_esc, sizeof(title_esc));
        json_escape(m.artist, artist_esc, sizeof(artist_esc));
        proto_printf("@OK %s%s{\"state\":\"%s\",\"title\":\"%s\",\"artist\":\"%s\",\"color\":\"#%06lx\"}\n",
                     id ? id : "", (id && *id) ? " " : "",
                     world_music_state_name(m.state), title_esc, artist_esc, (unsigned long)m.color);
        return;
    }
    if (strcmp(sub, "pause") == 0) {
        world_music_t m;
        world_get_music(&m);
        const char *title = m.title[0] ? m.title : "Paused";
        const char *artist = m.artist[0] ? m.artist : "Spotify";
        world_set_music(MUSIC_PAUSED, "", title, artist, m.duration_ms, m.progress_ms, m.color, true);
        send_ok(id, "{\"state\":\"paused\"}");
        return;
    }
    if (strcmp(sub, "off") == 0) {
        world_clear_music(true);
        spotify_trigger_poll();
        send_ok(id, "{\"state\":\"none\"}");
        return;
    }
    send_err(id, "bad_arg", "usage: music status|play|pause|off");
}

static void run_line(char *line)
{
    while (*line == ' ' || *line == '\t') line++;
    if (!*line) return;

    char id_buf[16] = {0};
    if (line[0] == '@') {
        line++;
        int n = 0;
        while (*line && *line != ' ' && *line != '\t') {
            if (n < (int)sizeof(id_buf) - 1) id_buf[n++] = *line;
            line++;
        }
        id_buf[n] = '\0';
        while (*line == ' ' || *line == '\t') line++;
        if (!*line) {
            send_err(id_buf, "bad_cmd", "empty command");
            return;
        }
    }
    const char *id = id_buf[0] ? id_buf : NULL;

    char *saveptr = NULL;
    char *cmd = strtok_r(line, " \t", &saveptr);
    if (!cmd) return;

    if (strcmp(cmd, "help") == 0) {
        print_help(id);
    } else if (strcmp(cmd, "ping") == 0) {
        char body[48];
        snprintf(body, sizeof(body), "{\"pong\":true,\"uptime_ms\":%lu}",
                 (unsigned long)(esp_timer_get_time() / 1000));
        send_ok(id, body);
    } else if (strcmp(cmd, "status") == 0) {
        cmd_status(id);
    } else if (strcmp(cmd, "time") == 0) {
        char *arg = strtok_r(NULL, " \t", &saveptr);
        int h = 0, m = 0, s = 0;
        if (arg && sscanf(arg, "%d:%d:%d", &h, &m, &s) >= 2 && world_set_time(h, m, s)) {
            char body[40];
            snprintf(body, sizeof(body), "{\"time\":\"%02d:%02d:%02d\"}", h, m, s);
            send_ok(id, body);
        } else {
            send_err(id, "bad_arg", "usage: time HH:MM[:SS]");
        }
    } else if (strcmp(cmd, "weather") == 0) {
        char *arg = strtok_r(NULL, " \t", &saveptr);
        if (world_set_weather_name(arg)) {
            char body[40];
            snprintf(body, sizeof(body), "{\"weather\":\"%s\"}", world_weather_name());
            send_ok(id, body);
        } else {
            send_err(id, "bad_arg", "usage: weather clear|rain|cold|hot|storm");
        }
    } else if (strcmp(cmd, "net") == 0) {
        char *arg = strtok_r(NULL, " \t", &saveptr);
        if (world_set_net_name(arg)) {
            char body[32];
            snprintf(body, sizeof(body), "{\"net\":\"%s\"}", world_net_name());
            send_ok(id, body);
        } else {
            send_err(id, "bad_arg", "usage: net none|up|down");
        }
    } else if (strcmp(cmd, "sneeze") == 0 || strcmp(cmd, "yawn") == 0 ||
               strcmp(cmd, "clock") == 0 || strcmp(cmd, "sleep") == 0 ||
               strcmp(cmd, "wink") == 0 || strcmp(cmd, "scene") == 0) {
        const char *sc = (strcmp(cmd, "scene") == 0) ? strtok_r(NULL, " \t", &saveptr) : cmd;
        if (!sc) {
            send_err(id, "bad_arg", "usage: scene sneeze|yawn|clock|sleep|wink");
            return;
        }
        if (!display_lock()) {
            send_err(id, "busy", "display lock failed");
            return;
        }
        const bool ok = ui_play_scene(sc);
        display_unlock();
        if (ok) {
            char body[40];
            snprintf(body, sizeof(body), "{\"scene\":\"%s\"}", sc);
            send_ok(id, body);
        } else {
            send_err(id, "bad_arg", "unknown scene");
        }
    } else if (strcmp(cmd, "face") == 0) {
        char *arg = strtok_r(NULL, " \t", &saveptr);
        if (!display_lock()) {
            send_err(id, "busy", "display lock failed");
            return;
        }
        bool ok = true;
        if (!arg || strcmp(arg, "next") == 0) {
            ui_double_click();
        } else if (strcmp(arg, "prev") == 0) {
            ui_prev_face();
        } else {
            const int idx = ui_face_find(arg);
            if (idx >= 0) ui_set_face(idx);
            else ok = false;
        }
        ui_status_t st;
        ui_get_status(&st);
        display_unlock();
        if (!ok) {
            send_err(id, "bad_arg", "unknown face");
            return;
        }
        char body[64];
        snprintf(body, sizeof(body), "{\"face\":\"%s\",\"face_index\":%d}", st.face_name, st.face_index);
        send_ok(id, body);
    } else if (strcmp(cmd, "btn") == 0) {
        char *arg = strtok_r(NULL, " \t", &saveptr);
        if (!arg) {
            send_err(id, "bad_arg", "usage: btn click|double|hold [ms]|hold_start|hold_end|long");
            return;
        }
        if (strcmp(arg, "hold") == 0) {
            int ms = 700;
            char *ms_arg = strtok_r(NULL, " \t", &saveptr);
            if (ms_arg && !parse_int(ms_arg, 50, 5000, &ms)) {
                send_err(id, "bad_arg", "hold ms must be 50..5000");
                return;
            }
            if (!display_lock()) {
                send_err(id, "busy", "display lock failed");
                return;
            }
            ui_hold_start();
            display_unlock();
            vTaskDelay(pdMS_TO_TICKS(ms));
            if (display_lock()) {
                ui_hold_end();
                display_unlock();
            }
            char body[48];
            snprintf(body, sizeof(body), "{\"btn\":\"hold\",\"ms\":%d}", ms);
            send_ok(id, body);
            return;
        }
        if (!display_lock()) {
            send_err(id, "busy", "display lock failed");
            return;
        }
        bool ok = true;
        if (strcmp(arg, "click") == 0) ui_click();
        else if (strcmp(arg, "double") == 0) ui_double_click();
        else if (strcmp(arg, "hold_start") == 0) ui_hold_start();
        else if (strcmp(arg, "hold_end") == 0) ui_hold_end();
        else if (strcmp(arg, "long") == 0) ui_long_press();
        else ok = false;
        display_unlock();
        if (!ok) {
            send_err(id, "bad_arg", "unknown button action");
            return;
        }
        char body[40];
        snprintf(body, sizeof(body), "{\"btn\":\"%s\"}", arg);
        send_ok(id, body);
    } else if (strcmp(cmd, "wifi") == 0) {
        cmd_wifi(id, saveptr);
    } else if (strcmp(cmd, "spotify") == 0) {
        cmd_spotify(id, saveptr);
    } else if (strcmp(cmd, "music") == 0) {
        cmd_music(id, saveptr);
    } else if (strcmp(cmd, "audio") == 0) {
        cmd_audio(id, saveptr);
    } else if (strcmp(cmd, "led") == 0) {
        cmd_led(id, saveptr);
    } else if (strcmp(cmd, "sfx") == 0) {
        cmd_sfx(id, saveptr);
    } else if (strcmp(cmd, "screen") == 0) {
        char *arg = strtok_r(NULL, " \t", &saveptr);
        if (arg && strcmp(arg, "dump") != 0) {
            send_err(id, "bad_arg", "usage: screen [dump]");
            return;
        }
        cmd_screen(id);
    } else {
        send_err(id, "unknown_cmd", "type help");
    }
}

static void console_task(void *arg)
{
    (void)arg;
    char line[CONSOLE_LINE_MAX];
    int len = 0;
    for (;;) {
        uint8_t c;
        if (usb_serial_jtag_read_bytes(&c, 1, portMAX_DELAY) != 1) continue;
        if (c == '\r' || c == '\n') {
            if (len > 0) {
                line[len] = '\0';
                run_line(line);
                fflush(stdout);
            }
            len = 0;
        } else if (c == '\b' || c == 0x7f) {
            if (len > 0) len--;
        } else if (len < (int)sizeof(line) - 1) {
            line[len++] = (char)c;
        }
    }
}

void console_init(void)
{
    s_tx_mutex = xSemaphoreCreateMutex();
    usb_serial_jtag_driver_config_t cfg = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
    cfg.tx_buffer_size = 2048;
    cfg.rx_buffer_size = 1024;
    if (usb_serial_jtag_driver_install(&cfg) != ESP_OK) {
        ESP_LOGE(TAG, "console unavailable");
        return;
    }
    usb_serial_jtag_vfs_use_driver();
    esp_log_set_vprintf(locked_vprintf);
    xTaskCreate(console_task, "console", 4096, NULL, 2, NULL);
    ESP_LOGI(TAG, "console ready, type help");
}

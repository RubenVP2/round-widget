// Faces of the round widget. Every face reacts to the room's sound:
//   0. companion - a little creature with expressive eyes (home face)
//   1. halo      - a ring lit by the spectrum, a glow where the sound "comes from"
//   2. eye       - one giant eye
//   3. clock     - hour and minute on orbits, the seconds a comet
//   4. spectrum  - 48 radial bars, lows at the bottom, highs at the top
//   5. orbits    - three rings that spin faster and thicken with the volume
//   6. orb       - a bubble that swells and shifts colour with the volume
#include "ui.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "audio.h"
#include "console.h"
#include "face_music.h"
#include "faces.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "glow.h"
#include "hearing.h"
#include "leds.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "lvgl.h"
#include "pet_brain.h"
#include "pet_face.h"
#include "world.h"

#ifndef UI_STATS
#define UI_STATS 0   // 1 = log frame rate and sound levels every 5 s
#endif

#define FACE_COUNT       8
#define FRAME_MS         40      // 25 fps
#define HOME_AFTER_MS    30000   // other faces go back to the companion after this
#define CENTER           120

typedef struct {
    lv_obj_t *screen;
    void (*update)(void);
} face_t;

static const char *const k_face_names[FACE_COUNT] = {
    "companion", "halo", "eye", "clock", "spectrum", "orbits", "orb", "music",
};

static face_t s_faces[FACE_COUNT];
static int s_current;
static int64_t s_last_input_us;

static SemaphoreHandle_t s_cap_req_mutex;
static SemaphoreHandle_t s_cap_mutex;
static SemaphoreHandle_t s_cap_done_sem;
static bool s_cap_pending;
static bool s_cap_ok;
static display_strip_cb_t s_cap_cb;
static void *s_cap_ctx;

// What every face hears, updated once per frame.
static hearing_t s_hearing;
static audio_frame_t s_frame;
static pet_world_t s_world;

static uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

// ---------- helpers ----------

static lv_obj_t *new_screen(lv_color_t bg)
{
    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, bg, 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(scr, false);
    return scr;
}

static lv_obj_t *new_ring(lv_obj_t *parent, int size, lv_color_t color)
{
    lv_obj_t *arc = lv_arc_create(parent);
    lv_obj_set_size(arc, size, size);
    lv_obj_center(arc);
    lv_arc_set_bg_angles(arc, 0, 360);
    lv_obj_remove_style(arc, NULL, LV_PART_KNOB);
    lv_obj_set_clickable(arc, false);
    lv_obj_set_style_arc_opa(arc, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_arc_color(arc, color, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(arc, true, LV_PART_INDICATOR);
    return arc;
}

static lv_obj_t *new_circle(lv_obj_t *parent)
{
    lv_obj_t *c = lv_obj_create(parent);
    lv_obj_remove_style_all(c);
    lv_obj_set_style_radius(c, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    return c;
}

// ---------- face 5: orbits ----------

typedef struct {
    lv_obj_t *arc;
    int angle_x10;   // tenths of a degree
    int speed_x10;   // per frame, negative = counter-clockwise
    int span;        // degrees at silence
    int width;       // px at silence
} orbit_t;

static orbit_t s_orbits[3];
static lv_obj_t *s_uptime_label;

static void orbits_update(void)
{
    const int level = audio_get_level();
    for (int i = 0; i < 3; i++) {
        orbit_t *o = &s_orbits[i];
        o->angle_x10 += o->speed_x10 * (1000 + 4 * level) / 1000;
        o->angle_x10 = (o->angle_x10 % 3600 + 3600) % 3600;
        lv_arc_set_rotation(o->arc, o->angle_x10 / 10);
        lv_arc_set_angles(o->arc, 0, o->span + level * 120 / AUDIO_MAX);
        lv_obj_set_style_arc_width(o->arc, o->width + level * 6 / AUDIO_MAX, LV_PART_INDICATOR);
    }

    const int64_t s = esp_timer_get_time() / 1000000;
    static int64_t last_s = -1;
    if (s != last_s) {
        last_s = s;
        lv_label_set_text_fmt(s_uptime_label, "%02d:%02d", (int)(s / 60) % 100, (int)(s % 60));
    }
}

static lv_obj_t *face_orbits(void)
{
    lv_obj_t *scr = new_screen(lv_color_hex(0x05060a));
    const struct { int size, speed, span, width; uint32_t color; } def[3] = {
        {232, 9, 90, 6, 0x00e5ff},
        {200, -6, 140, 4, 0xff2d95},
        {170, 12, 60, 3, 0xffd60a},
    };
    for (int i = 0; i < 3; i++) {
        s_orbits[i] = (orbit_t){
            .arc = new_ring(scr, def[i].size, lv_color_hex(def[i].color)),
            .speed_x10 = def[i].speed * 10 / 3,
            .span = def[i].span,
            .width = def[i].width,
        };
    }

    s_uptime_label = lv_label_create(scr);
    lv_obj_set_style_text_font(s_uptime_label, &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_color(s_uptime_label, lv_color_white(), 0);
    lv_label_set_text(s_uptime_label, "00:00");
    lv_obj_center(s_uptime_label);

    lv_obj_t *hint = lv_label_create(scr);
    lv_obj_set_style_text_font(hint, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(hint, lv_color_hex(0x8a8fa3), 0);
    lv_label_set_text(hint, "uptime");
    lv_obj_align(hint, LV_ALIGN_CENTER, 0, 38);
    return scr;
}

// ---------- face 4: spectrum ring ----------

#define BAR_INNER  58
#define BAR_MIN    5
#define BAR_RANGE  52

static lv_obj_t *s_spectrum_canvas;
static lv_obj_t *s_spectrum_core;
static int16_t s_bar_cos[AUDIO_BANDS];   // Q15, right half of the circle
static int16_t s_bar_sin[AUDIO_BANDS];
static uint16_t s_bars[AUDIO_BANDS];
static uint16_t s_peaks[AUDIO_BANDS];

static void draw_bar(lv_layer_t *layer, lv_draw_line_dsc_t *d, int cos_q15, int sin_q15, int r0, int r1)
{
    d->p1.x = CENTER + (cos_q15 * r0 >> 15);
    d->p1.y = CENTER + (sin_q15 * r0 >> 15);
    d->p2.x = CENTER + (cos_q15 * r1 >> 15);
    d->p2.y = CENTER + (sin_q15 * r1 >> 15);
    lv_draw_line(layer, d);
}

static void spectrum_draw_cb(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_draw_line_dsc_t bar;
    // Square ends: round caps cost an extra anti-aliased circle per line.
    lv_draw_line_dsc_init(&bar);
    bar.width = 4;

    lv_draw_line_dsc_t cap;
    lv_draw_line_dsc_init(&cap);
    cap.width = 3;
    cap.color = lv_color_white();

    for (int b = 0; b < AUDIO_BANDS; b++) {
        const int len = BAR_MIN + s_bars[b] * BAR_RANGE / AUDIO_MAX;
        const int peak = BAR_INNER + BAR_MIN + s_peaks[b] * BAR_RANGE / AUDIO_MAX + 5;
        bar.color = lv_color_hsv_to_rgb(190 + b * 5, 85, 55 + s_bars[b] * 45 / AUDIO_MAX);
        // Right half, then its mirror image on the left.
        draw_bar(layer, &bar, s_bar_cos[b], s_bar_sin[b], BAR_INNER, BAR_INNER + len);
        draw_bar(layer, &bar, -s_bar_cos[b], s_bar_sin[b], BAR_INNER, BAR_INNER + len);
        draw_bar(layer, &cap, s_bar_cos[b], s_bar_sin[b], peak, peak + 1);
        draw_bar(layer, &cap, -s_bar_cos[b], s_bar_sin[b], peak, peak + 1);
    }
}

static void spectrum_update(void)
{
    audio_get_bands(s_bars);
    for (int b = 0; b < AUDIO_BANDS; b++) {
        if (s_bars[b] >= s_peaks[b]) s_peaks[b] = s_bars[b];
        else s_peaks[b] = s_peaks[b] > 12 ? s_peaks[b] - 12 : 0;
    }
    const int core = 36 + audio_get_level() * 40 / AUDIO_MAX;
    lv_obj_set_size(s_spectrum_core, core, core);
    lv_obj_center(s_spectrum_core);
    lv_obj_invalidate(s_spectrum_canvas);
}

static lv_obj_t *face_spectrum(void)
{
    lv_obj_t *scr = new_screen(lv_color_hex(0x07040f));

    // Bars start at the bottom (lows) and climb both sides to the top (highs).
    for (int b = 0; b < AUDIO_BANDS; b++) {
        const float deg = 90.0f - (b + 0.5f) * 180.0f / AUDIO_BANDS;
        const float rad = deg * (float)M_PI / 180.0f;
        s_bar_cos[b] = (int16_t)lrintf(cosf(rad) * 32767.0f);
        s_bar_sin[b] = (int16_t)lrintf(sinf(rad) * 32767.0f);
    }

    s_spectrum_canvas = lv_obj_create(scr);
    lv_obj_remove_style_all(s_spectrum_canvas);
    lv_obj_set_size(s_spectrum_canvas, LV_PCT(100), LV_PCT(100));
    lv_obj_add_event_cb(s_spectrum_canvas, spectrum_draw_cb, LV_EVENT_DRAW_MAIN, NULL);

    s_spectrum_core = new_circle(scr);
    lv_obj_set_style_bg_color(s_spectrum_core, lv_color_hex(0xf72585), 0);
    lv_obj_set_style_bg_grad_color(s_spectrum_core, lv_color_hex(0x4cc9f0), 0);
    lv_obj_set_style_bg_grad_dir(s_spectrum_core, LV_GRAD_DIR_VER, 0);
    return scr;
}

// ---------- face 6: orb ----------

static lv_obj_t *s_orb;
static lv_obj_t *s_orb_halo;
static int s_orb_phase;

static void orb_update(void)
{
    const int level = audio_get_level();
    s_orb_phase = (s_orb_phase + 1) % 100;
    const int breathe = (s_orb_phase < 50 ? s_orb_phase : 100 - s_orb_phase) / 5;  // 0..10 px
    const int size = 70 + breathe + level * 120 / AUDIO_MAX;
    const int hue = (140 + level * 200 / AUDIO_MAX) % 360;

    lv_obj_set_size(s_orb, size, size);
    lv_obj_center(s_orb);
    lv_obj_set_style_bg_color(s_orb, lv_color_hsv_to_rgb(hue, 70, 100), 0);
    lv_obj_set_style_bg_grad_color(s_orb, lv_color_hsv_to_rgb((hue + 60) % 360, 90, 80), 0);

    lv_obj_set_size(s_orb_halo, size + 30, size + 30);
    lv_obj_center(s_orb_halo);
    lv_obj_set_style_bg_color(s_orb_halo, lv_color_hsv_to_rgb(hue, 60, 40), 0);
}

static lv_obj_t *face_orb(void)
{
    lv_obj_t *scr = new_screen(lv_color_black());
    s_orb_halo = new_circle(scr);
    lv_obj_set_style_bg_opa(s_orb_halo, LV_OPA_40, 0);
    s_orb = new_circle(scr);
    lv_obj_set_style_bg_grad_dir(s_orb, LV_GRAD_DIR_VER, 0);
    orb_update();
    return scr;
}

// ---------- face 0: companion ----------

static pet_brain_t s_pet;

static void companion_update(void)
{
    const uint32_t now = now_ms();
    static pet_mood_t last_mood = PET_IDLE;
    static pet_act_t last_act = PET_ACT_NONE;

    pet_brain_step(&s_pet, now, &s_hearing, &s_world);
    pet_face_render(pet_brain_pose(&s_pet), now, &s_world);

    if (s_pet.mood != last_mood) {
        ESP_LOGI("pet", "%s -> %s", pet_mood_name(last_mood), pet_mood_name(s_pet.mood));
        console_emit_mood_event(pet_mood_name(last_mood), pet_mood_name(s_pet.mood));
        last_mood = s_pet.mood;
    }
    if (s_pet.act != last_act) {
        if (s_pet.act != PET_ACT_NONE) {
            ESP_LOGI("pet", "scene: %s", pet_act_name(s_pet.act));
            console_emit_scene_event(pet_act_name(s_pet.act));
        }
        last_act = s_pet.act;
    }
}

static void halo_update(void) { face_halo_update(&s_hearing, s_frame.bands, now_ms()); }
static void eye_update(void) { face_eye_update(&s_hearing, s_frame.bands, now_ms()); }
static void clock_update(void) { face_clock_update(&s_hearing, now_ms()); }
static void music_update(void) { face_music_update(&s_hearing, s_frame.bands, now_ms()); }

// ---------- LEDs ----------

// The RGB LEDs (if enabled in menuconfig) echo the screen: the glow of the
// sound, or the creature's eyes; a slow blue breath while it sleeps; a white
// flash when it jumps or winks.
static void update_leds(void)
{
    static int r_x16, g_x16, b_x16, a_x100;
    const uint32_t now = now_ms();
    const pet_pose_t *pose = pet_brain_pose(&s_pet);
    const int glow = (s_current == 0) ? pose->halo_glow : s_hearing.glow;   // 0..1000
    uint32_t color;
    int alpha;   // 0..100

    if (s_current == 0 && s_pet.mood == PET_SLEEP) {
        color = 0x2a5cff;
        alpha = 12 + 15 + (lv_trigo_sin((int16_t)((now * 360 / 4000) % 360)) * 15 >> LV_TRIGO_SHIFT);
    } else if (s_current == 0) {
        color = glow > 150 ? pose->halo_color : pose->color;
        alpha = 14 + 55 * glow / 1000;
    } else if (s_current == 7 && (s_world.music == MUSIC_TRACK || s_world.music == MUSIC_PODCAST)) {
        color = s_world.music_color ? s_world.music_color : 0x1db954;
        const int pulse = 18 + (lv_trigo_sin((int16_t)((now * 360 / 2400) % 360)) * 14 >> LV_TRIGO_SHIFT);
        alpha = 20 + pulse + 30 * s_hearing.level / 1000;
    } else {
        color = s_current == 3 ? 0xffd23f : hear_kind_color(s_hearing.kind);
        alpha = 12 + 60 * s_hearing.level / 1000;
    }
    if (s_current == 0 && pose->led_flash) {
        color = 0xffffff;
        alpha = 85;
    }

    // Ease the colour (40 %) and the brightness (35 %) per frame.
    r_x16 += ((int)((color >> 16) & 0xff) * 16 - r_x16) * 4 / 10;
    g_x16 += ((int)((color >> 8) & 0xff) * 16 - g_x16) * 4 / 10;
    b_x16 += ((int)(color & 0xff) * 16 - b_x16) * 4 / 10;
    a_x100 += (alpha * 100 - a_x100) * 35 / 100;
    const uint32_t r = (uint32_t)(r_x16 / 16 * a_x100 / 10000);
    const uint32_t g = (uint32_t)(g_x16 / 16 * a_x100 / 10000);
    const uint32_t b = (uint32_t)(b_x16 / 16 * a_x100 / 10000);
    leds_set((r << 16) | (g << 8) | b);
}

// ---------- navigation ----------

static void show_face(int index)
{
    s_current = index;
    lv_screen_load_anim(s_faces[index].screen, LV_SCR_LOAD_ANIM_FADE_IN, 350, 0, false);
}

static void frame_timer_cb(lv_timer_t *t)
{
    (void)t;
    audio_get_frame(&s_frame);
    const hear_input_t in = {
        .level = s_frame.level,
        .bands = s_frame.bands,
        .tonal = s_frame.tonal,
        .pitch_hz = s_frame.pitch_hz,
    };
    hearing_step(&s_hearing, now_ms(), &in);
    world_get(&s_world);

    s_faces[s_current].update();
    update_leds();
    console_on_audio_frame(now_ms(), &s_hearing, &s_frame);

    const bool stay_on_music = (s_current == 7) &&
                               (s_world.music == MUSIC_TRACK || s_world.music == MUSIC_PODCAST);
    if (s_current != 0 && !stay_on_music &&
        esp_timer_get_time() - s_last_input_us > HOME_AFTER_MS * 1000LL) {
        show_face(0);
    }

#if UI_STATS
    static int frames;
    static int64_t since;
    const int64_t now = esp_timer_get_time();
    if (since == 0) since = now;
    if (++frames, now - since >= 5000000) {
        ESP_LOGI("ui", "face %d: %d.%d fps, level %d avg %d, %s, centroid %d, tonal %d at %d Hz, heap %u",
                 s_current, frames * 10 / 5 / 10, frames * 10 / 5 % 10, s_hearing.level, s_hearing.avg,
                 hear_kind_name(s_hearing.kind), s_hearing.centroid, s_frame.tonal, s_frame.pitch_hz,
                 (unsigned)esp_get_free_heap_size());
        frames = 0;
        since = now;
    }
#endif

    display_strip_cb_t cap_cb = NULL;
    void *cap_ctx = NULL;
    if (s_cap_mutex && xSemaphoreTake(s_cap_mutex, 0) == pdTRUE) {
        if (s_cap_pending) {
            cap_cb = s_cap_cb;
            cap_ctx = s_cap_ctx;
        }
        xSemaphoreGive(s_cap_mutex);
    }
    if (cap_cb) {
        const bool ok = display_capture(cap_cb, cap_ctx);
        if (xSemaphoreTake(s_cap_mutex, portMAX_DELAY) == pdTRUE) {
            s_cap_ok = ok;
            s_cap_pending = false;
            s_cap_cb = NULL;
            s_cap_ctx = NULL;
            xSemaphoreGive(s_cap_mutex);
        }
        xSemaphoreGive(s_cap_done_sem);
    }
}

int ui_face_count(void)
{
    return FACE_COUNT;
}

const char *ui_face_name(int index)
{
    return (index >= 0 && index < FACE_COUNT) ? k_face_names[index] : "?";
}

int ui_face_find(const char *name_or_index)
{
    if (!name_or_index || !*name_or_index) return -1;
    for (int i = 0; i < FACE_COUNT; i++) {
        if (strcmp(name_or_index, k_face_names[i]) == 0) return i;
    }
    char *end = NULL;
    const long idx = strtol(name_or_index, &end, 10);
    if (end != name_or_index && *end == '\0' && idx >= 0 && idx < FACE_COUNT) {
        return (int)idx;
    }
    return -1;
}

void ui_set_face(int index)
{
    if (index < 0 || index >= FACE_COUNT) return;
    s_last_input_us = esp_timer_get_time();
    if (index != s_current) {
        show_face(index);
        audio_chirp(1800, 2400, 40);
    }
}

void ui_prev_face(void)
{
    s_last_input_us = esp_timer_get_time();
    show_face((s_current + FACE_COUNT - 1) % FACE_COUNT);
    audio_chirp(2400, 1800, 40);
}

bool ui_play_scene(const char *name)
{
    if (!name) return false;
    enum { SC_SNEEZE, SC_YAWN, SC_CLOCK, SC_SLEEP, SC_WINK } sc;
    if (strcmp(name, "sneeze") == 0) sc = SC_SNEEZE;
    else if (strcmp(name, "yawn") == 0) sc = SC_YAWN;
    else if (strcmp(name, "clock") == 0) sc = SC_CLOCK;
    else if (strcmp(name, "sleep") == 0) sc = SC_SLEEP;
    else if (strcmp(name, "wink") == 0) sc = SC_WINK;
    else return false;

    s_last_input_us = esp_timer_get_time();
    if (s_current != 0) show_face(0);
    switch (sc) {
    case SC_SNEEZE: pet_brain_sneeze(&s_pet); break;
    case SC_YAWN:   pet_brain_yawn(&s_pet); break;
    case SC_CLOCK:  pet_brain_show_time(&s_pet); break;
    case SC_SLEEP:  pet_brain_toggle_sleep(&s_pet); break;
    case SC_WINK:   pet_brain_wink(&s_pet); break;
    }
    return true;
}

void ui_get_status(ui_status_t *out)
{
    if (!out) return;
    out->face_index = s_current;
    out->face_name = ui_face_name(s_current);
    out->mood = pet_mood_name(s_pet.mood);
    out->act = pet_act_name(s_pet.act);
    out->level = s_hearing.level;
    out->avg = s_hearing.avg;
    out->sound_kind = hear_kind_name(s_hearing.kind);
    out->centroid = s_hearing.centroid;
    out->tonal = s_frame.tonal;
    out->pitch_hz = s_frame.pitch_hz;
    out->angle = s_hearing.angle;
    out->glow = s_hearing.glow;
    memcpy(out->bands, s_frame.bands, sizeof(out->bands));
    out->heap_free = (uint32_t)esp_get_free_heap_size();
    out->uptime_ms = now_ms();
}

void ui_audio_cfg_defaults(ui_audio_cfg_t *cfg)
{
    if (!cfg) return;
    hearing_config_defaults(&cfg->hear);
    cfg->dance_onsets = 5;
    cfg->dance_window_ms = 6000;
    cfg->dance_min_avg = 90;
}

void ui_get_audio_cfg(ui_audio_cfg_t *out)
{
    if (!out) return;
    hearing_get_config(&s_hearing, &out->hear);
    pet_brain_get_dance_config(&s_pet, &out->dance_onsets, &out->dance_window_ms, &out->dance_min_avg);
}

void ui_set_audio_cfg(const ui_audio_cfg_t *cfg)
{
    if (!cfg) return;
    hearing_set_config(&s_hearing, &cfg->hear);
    pet_brain_set_dance_config(&s_pet, cfg->dance_onsets, cfg->dance_window_ms, cfg->dance_min_avg);
}

bool ui_request_screenshot(display_strip_cb_t cb, void *ctx, uint32_t timeout_ms)
{
    if (!cb || !s_cap_req_mutex || !s_cap_mutex || !s_cap_done_sem) return false;
    if (xSemaphoreTake(s_cap_req_mutex, pdMS_TO_TICKS(timeout_ms)) != pdTRUE) return false;

    xSemaphoreTake(s_cap_done_sem, 0);
    xSemaphoreTake(s_cap_mutex, portMAX_DELAY);
    s_cap_cb = cb;
    s_cap_ctx = ctx;
    s_cap_ok = false;
    s_cap_pending = true;
    xSemaphoreGive(s_cap_mutex);

    bool ok = false;
    if (xSemaphoreTake(s_cap_done_sem, pdMS_TO_TICKS(timeout_ms)) == pdTRUE) {
        xSemaphoreTake(s_cap_mutex, portMAX_DELAY);
        ok = s_cap_ok;
        xSemaphoreGive(s_cap_mutex);
    } else {
        xSemaphoreTake(s_cap_mutex, portMAX_DELAY);
        s_cap_pending = false;
        s_cap_cb = NULL;
        s_cap_ctx = NULL;
        xSemaphoreGive(s_cap_mutex);
    }

    xSemaphoreGive(s_cap_req_mutex);
    return ok;
}

void ui_click(void)
{
    s_last_input_us = esp_timer_get_time();
    if (s_current == 0) {
        pet_brain_click(&s_pet);
    } else {
        show_face(0);
        audio_beep(2200, 25);
    }
}

void ui_double_click(void)
{
    s_last_input_us = esp_timer_get_time();
    show_face((s_current + 1) % FACE_COUNT);
    audio_chirp(1800, 2400, 40);
}

void ui_hold_start(void)
{
    s_last_input_us = esp_timer_get_time();
    if (s_current == 0) pet_brain_hold_start(&s_pet);
}

void ui_hold_end(void)
{
    s_last_input_us = esp_timer_get_time();
    if (s_current == 0) pet_brain_hold_end(&s_pet);
}

void ui_long_press(void)
{
    s_last_input_us = esp_timer_get_time();
    if (s_current != 0) show_face(0);
    pet_brain_toggle_sleep(&s_pet);
}

void ui_init(void)
{
    static const pet_voice_t voice = {
        .chirp = audio_chirp,
        .vibrato = audio_vibrato,
        .noise = audio_noise,
        .rest = audio_rest,
        .purr = audio_purr,
    };
    glow_init();
    hearing_init(&s_hearing, esp_random());
    pet_brain_init(&s_pet, esp_random(), &voice);
    world_get(&s_world);
    s_faces[0] = (face_t){pet_face_create(), companion_update};
    s_faces[1] = (face_t){face_halo_create(), halo_update};
    s_faces[2] = (face_t){face_eye_create(), eye_update};
    s_faces[3] = (face_t){face_clock_create(), clock_update};
    s_faces[4] = (face_t){face_spectrum(), spectrum_update};
    s_faces[5] = (face_t){face_orbits(), orbits_update};
    s_faces[6] = (face_t){face_orb(), orb_update};
    s_faces[7] = (face_t){face_music_create(), music_update};

    s_cap_req_mutex = xSemaphoreCreateMutex();
    s_cap_mutex = xSemaphoreCreateMutex();
    s_cap_done_sem = xSemaphoreCreateBinary();

    s_current = 0;
    companion_update();
    lv_screen_load(s_faces[0].screen);
    lv_timer_create(frame_timer_cb, FRAME_MS, NULL);
}

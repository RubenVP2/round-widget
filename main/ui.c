// Faces of the round widget. Every face reacts to the room's sound:
//   0. companion - a little creature with expressive eyes (home face)
//   1. spectrum  - 48 radial bars, lows at the bottom, highs at the top
//   2. orbits    - three rings that spin faster and thicken with the volume
//   3. orb       - a bubble that swells and shifts colour with the volume
#include "ui.h"

#include <math.h>

#include "audio.h"
#include "display.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "lvgl.h"
#include "pet_brain.h"
#include "pet_face.h"

#ifndef UI_STATS
#define UI_STATS 0   // 1 = log frame rate and sound levels every 5 s
#endif

#define FACE_COUNT       4
#define FRAME_MS         40      // 25 fps
#define HOME_AFTER_MS    30000   // other faces go back to the companion after this
#define BRIGHTNESS_AWAKE 80
#define BRIGHTNESS_SLEEP 8
#define CENTER           120

typedef struct {
    lv_obj_t *screen;
    void (*update)(void);
} face_t;

static face_t s_faces[FACE_COUNT];
static int s_current;
static int64_t s_last_input_us;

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

// ---------- face 0: orbits ----------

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

// ---------- face 1: spectrum ring ----------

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

// ---------- face 2: orb ----------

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

    pet_brain_step(&s_pet, now, audio_get_level());
    pet_face_render(pet_brain_pose(&s_pet), now);

    if (s_pet.mood != last_mood) {
        ESP_LOGI("pet", "%s -> %s", pet_mood_name(last_mood), pet_mood_name(s_pet.mood));
        last_mood = s_pet.mood;
    }
}

// Dim the screen while the companion sleeps on screen.
static void update_brightness(void)
{
    static int current = -1;
    const int wanted = (s_current == 0 && s_pet.mood == PET_SLEEP) ? BRIGHTNESS_SLEEP : BRIGHTNESS_AWAKE;
    if (wanted != current) {
        display_set_brightness(wanted);
        current = wanted;
    }
}

// ---------- navigation ----------

static void show_face(int index)
{
    s_current = index;
    lv_screen_load_anim(s_faces[index].screen, LV_SCR_LOAD_ANIM_FADE_IN, 350, 0, false);
}

static void frame_timer_cb(lv_timer_t *t)
{
    s_faces[s_current].update();
    update_brightness();

    if (s_current != 0 && esp_timer_get_time() - s_last_input_us > HOME_AFTER_MS * 1000LL) {
        show_face(0);
    }

#if UI_STATS
    static int frames;
    static int64_t since;
    const int64_t now = esp_timer_get_time();
    if (since == 0) since = now;
    if (++frames, now - since >= 5000000) {
        uint16_t bands[AUDIO_BANDS];
        audio_get_bands(bands);
        ESP_LOGI("ui", "face %d: %d.%d fps, level %d, bands lo %d mid %d hi %d", s_current,
                 frames * 10 / 5 / 10, frames * 10 / 5 % 10, audio_get_level(), bands[2], bands[12], bands[20]);
        frames = 0;
        since = now;
    }
#endif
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

void ui_long_press(void)
{
    s_last_input_us = esp_timer_get_time();
    if (s_current != 0) show_face(0);
    pet_brain_toggle_sleep(&s_pet);
}

void ui_init(void)
{
    pet_brain_init(&s_pet, esp_random(), audio_chirp);
    s_faces[0] = (face_t){pet_face_create(), companion_update};
    s_faces[1] = (face_t){face_spectrum(), spectrum_update};
    s_faces[2] = (face_t){face_orbits(), orbits_update};
    s_faces[3] = (face_t){face_orb(), orb_update};

    s_current = 0;
    companion_update();
    lv_screen_load(s_faces[0].screen);
    lv_timer_create(frame_timer_cb, FRAME_MS, NULL);
}

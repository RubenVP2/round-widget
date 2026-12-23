// Companion face renderer.
//
// Back to front:
//   - the horizon: a soft glow at the bottom (dawn, dusk, night, heat)
//   - the halo: a glow disc and an arc on the edge, where the sound "comes from"
//   - each eye: a glowing rounded rectangle with two black "lids" as children
//     (a top lid that slides down, a bottom ellipse that rises for "^ ^")
//   - floating z's
//   - an effects layer drawn by hand: rain drops, frost, the Wi-Fi dots, the time
//     in the eyes; only the small areas that change are invalidated
//   - the button-hold gauge, and a white sheet for lightning
// Only objects whose geometry or colour actually changed are touched, so LVGL
// redraws as little as possible.
#include "pet_face.h"

#include <math.h>
#include <stdlib.h>

#include "glow.h"
#include "world.h"

#define CX        120
#define CY        112
#define EASE_PCT  35      // how far the face moves toward its target per frame
#define GLOW      7       // px of halo around each eye
#define ZZZ_COUNT 3
#define ZZZ_CYCLE 3000
#define EDGE_R    116     // radius of the halo arc and the hold gauge

#define RAIN_MAX     11
#define RAIN_R       113
#define FROST_COUNT  18
#define FROST_R      112

typedef struct { int16_t x, y, w, h; } rect_t;

typedef struct {
    lv_obj_t *glow, *eye, *lid_top, *lid_bottom, *shine, *cheek;
    rect_t r_glow, r_eye, r_top, r_bottom, r_shine, r_cheek;
} eye_t;

typedef struct {
    int32_t a_mdeg;     // millidegrees down from the top, along one side
    int32_t v;          // millidegrees per ms
    int8_t side;        // +1 right, -1 left
    lv_area_t box;      // last drawn area
} drop_t;

typedef struct {
    int16_t angle;
    uint8_t size;
    uint32_t start;
} crystal_t;

static eye_t s_eyes[2];
static lv_obj_t *s_zzz[ZZZ_COUNT];
static lv_obj_t *s_horizon, *s_fx, *s_charge, *s_flash;
static lv_obj_t *s_toast, *s_toast_title, *s_toast_artist;
static uint32_t s_toast_seq, s_toast_start;
static int s_toast_opa = -1;
static edge_glow_t s_edge;
static pet_pose_t s_cur;
static lv_color_t s_color, s_halo_color;
static uint8_t s_cheeks = 255;   // force the first update
static bool s_have_pose, s_eyes_hidden;

// effects state
static drop_t s_drops[RAIN_MAX];
static int s_drop_count;
static crystal_t s_frost[FROST_COUNT];
static bool s_frost_on;
static uint32_t s_rng = 0x1234567u;
static uint8_t s_digits;
static char s_time[4];
static bool s_wifi_dots;
static uint32_t s_now;

// ---------- helpers ----------

static int rnd_range(int lo, int hi)
{
    s_rng ^= s_rng << 13;
    s_rng ^= s_rng >> 17;
    s_rng ^= s_rng << 5;
    return lo + (int)(s_rng % (uint32_t)(hi - lo + 1));
}

static lv_obj_t *blob(lv_obj_t *parent, lv_color_t color, int radius)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(o, color, 0);
    lv_obj_set_style_radius(o, radius, 0);
    lv_obj_set_scrollable(o, false);
    lv_obj_set_clickable(o, false);
    return o;
}

static lv_obj_t *edge_arc(lv_obj_t *parent, lv_color_t color, int width)
{
    lv_obj_t *arc = lv_arc_create(parent);
    lv_obj_set_size(arc, EDGE_R * 2, EDGE_R * 2);
    lv_obj_center(arc);
    lv_obj_remove_style(arc, NULL, LV_PART_KNOB);
    lv_obj_set_clickable(arc, false);
    lv_obj_set_style_arc_opa(arc, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_arc_width(arc, width, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(arc, color, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(arc, true, LV_PART_INDICATOR);
    lv_arc_set_bg_angles(arc, 0, 360);
    lv_obj_set_hidden(arc, true);
    return arc;
}

// Apply a rectangle only if it changed; hide the object when it is empty.
static void place(lv_obj_t *o, rect_t *cache, int x, int y, int w, int h)
{
    const bool visible = w > 0 && h > 0;
    const rect_t r = {(int16_t)x, (int16_t)y, (int16_t)w, (int16_t)h};
    if (!visible) {
        if (cache->w != 0 || cache->h != 0) lv_obj_set_hidden(o, true);
        *cache = (rect_t){0};
        return;
    }
    if (cache->w == 0 && cache->h == 0) lv_obj_set_hidden(o, false);
    if (r.x != cache->x || r.y != cache->y) lv_obj_set_pos(o, r.x, r.y);
    if (r.w != cache->w || r.h != cache->h) lv_obj_set_size(o, r.w, r.h);
    *cache = r;
}

static int ease(int cur, int target)
{
    int step = (target - cur) * EASE_PCT / 100;
    if (step == 0 && cur != target) step = target > cur ? 1 : -1;
    return cur + step;
}

static void set_hidden(lv_obj_t *o, bool hidden)
{
    if (hidden) lv_obj_set_hidden(o, true);
    else lv_obj_set_hidden(o, false);
}

// A point on a circle around the centre; angle in degrees, 0 = top, clockwise.
static lv_point_t on_circle(int angle, int r)
{
    angle = ((angle % 360) + 360) % 360;
    return (lv_point_t){
        .x = 120 + (lv_trigo_sin((int16_t)angle) * r >> LV_TRIGO_SHIFT),
        .y = 120 - (lv_trigo_cos((int16_t)angle) * r >> LV_TRIGO_SHIFT),
    };
}

static void invalidate_box(const lv_area_t *a)
{
    if (a->x2 > a->x1) lv_obj_invalidate_area(s_fx, a);
}

static lv_area_t box_around(lv_point_t p, lv_point_t q, int pad)
{
    return (lv_area_t){
        .x1 = LV_MIN(p.x, q.x) - pad, .y1 = LV_MIN(p.y, q.y) - pad,
        .x2 = LV_MAX(p.x, q.x) + pad, .y2 = LV_MAX(p.y, q.y) + pad,
    };
}

// ---------- effects layer: drawn by hand ----------

// Seven segments, each a rounded bar like the eyes. bits: a b c d e f g
static const uint8_t k_segments[11] = {
    0x7e, 0x30, 0x6d, 0x79, 0x33, 0x5b, 0x5f, 0x70, 0x7f, 0x7b,
    0x01,   // '-' : time unknown
};

static void draw_digit(lv_layer_t *layer, int glyph, int cx, int cy, int reveal)
{
    const int W = 26, H = 50 * reveal / 100, T = 7;
    if (H < 4) return;
    const int x = cx - W / 2, y = cy - H / 2, th = T * reveal / 100 < 3 ? 3 : T;
    // Segment boxes: x, y, w, h
    const int16_t seg[7][4] = {
        {x + T / 2, y, W - T, th},                              // a
        {x + W - T, y + th / 2, T, H / 2 - th / 2},             // b
        {x + W - T, y + H / 2, T, H / 2 - th / 2},              // c
        {x + T / 2, y + H - th, W - T, th},                     // d
        {x, y + H / 2, T, H / 2 - th / 2},                      // e
        {x, y + th / 2, T, H / 2 - th / 2},                     // f
        {x + T / 2, y + H / 2 - th / 2, W - T, th},             // g
    };
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = s_color;
    for (int k = 0; k < 7; k++) {
        if (!(k_segments[glyph] & (0x40 >> k))) continue;
        const int16_t *s = seg[k];
        if (s[2] <= 0 || s[3] <= 0) continue;
        lv_area_t a = {s[0] - 3, s[1] - 3, s[0] + s[2] + 2, s[1] + s[3] + 2};
        d.radius = (LV_MIN(s[2], s[3]) + 6) / 2;
        d.bg_opa = LV_OPA_20;
        lv_draw_rect(layer, &d, &a);
        a = (lv_area_t){s[0], s[1], s[0] + s[2] - 1, s[1] + s[3] - 1};
        d.radius = LV_MIN(s[2], s[3]) / 2;
        d.bg_opa = LV_OPA_COVER;
        lv_draw_rect(layer, &d, &a);
    }
}

static lv_point_t drop_point(const drop_t *d, int back_mdeg)
{
    const int a = (d->a_mdeg - back_mdeg) / 1000;
    return on_circle(d->side > 0 ? a : 360 - a, RAIN_R);
}

static void fx_draw_cb(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    edge_glow_draw(&s_edge, layer);

    // Rain drops sliding along the edge, with a short trail.
    if (s_drop_count > 0) {
        lv_draw_line_dsc_t trail;
        lv_draw_line_dsc_init(&trail);
        trail.width = 2;
        trail.color = lv_color_hex(0x8fd3ff);
        trail.opa = LV_OPA_30;
        trail.round_end = 1;
        lv_draw_rect_dsc_t drop;
        lv_draw_rect_dsc_init(&drop);
        drop.bg_color = lv_color_hex(0xbee8ff);
        drop.bg_opa = 220;
        drop.radius = LV_RADIUS_CIRCLE;
        for (int i = 0; i < s_drop_count; i++) {
            const lv_point_t p = drop_point(&s_drops[i], 0), q = drop_point(&s_drops[i], 7000);
            trail.p1.x = q.x;
            trail.p1.y = q.y;
            trail.p2.x = p.x;
            trail.p2.y = p.y;
            lv_draw_line(layer, &trail);
            const lv_area_t a = {p.x - 2, p.y - 2, p.x + 2, p.y + 2};
            lv_draw_rect(layer, &drop, &a);
        }
    }

    // Frost: small six-armed crystals on the edge.
    if (s_frost_on) {
        lv_draw_line_dsc_t arm;
        lv_draw_line_dsc_init(&arm);
        arm.width = 1;
        arm.color = lv_color_hex(0xd2f0ff);
        arm.opa = 180;
        for (int i = 0; i < FROST_COUNT; i++) {
            const crystal_t *c = &s_frost[i];
            if ((int32_t)(s_now - c->start) <= 0) continue;
            const uint32_t t = s_now - c->start;
            const int g = (int)(t >= 1800 ? c->size : c->size * t / 1800);
            if (g < 1) continue;
            const lv_point_t o = on_circle(c->angle, FROST_R);
            for (int k = 0; k < 3; k++) {
                const int a = c->angle + k * 60;
                const int dx = lv_trigo_cos((int16_t)(a % 360)) * g >> LV_TRIGO_SHIFT;
                const int dy = lv_trigo_sin((int16_t)(a % 360)) * g >> LV_TRIGO_SHIFT;
                arm.p1.x = o.x - dx;
                arm.p1.y = o.y - dy;
                arm.p2.x = o.x + dx;
                arm.p2.y = o.y + dy;
                lv_draw_line(layer, &arm);
            }
        }
    }

    // Wi-Fi lost: three pale dots at the top, pulsing one after the other.
    if (s_wifi_dots) {
        lv_draw_rect_dsc_t dot;
        lv_draw_rect_dsc_init(&dot);
        dot.bg_color = lv_color_hex(0xb4c8d2);
        dot.radius = LV_RADIUS_CIRCLE;
        for (int i = 0; i < 3; i++) {
            const int s = lv_trigo_sin((int16_t)(((int)(s_now * 360 / 2500) - i * 40) % 360 + 360) % 360);
            dot.bg_opa = (lv_opa_t)(64 + (s > 0 ? s * 64 / 32767 : 0));
            const lv_area_t a = {106 + i * 12, 20, 110 + i * 12, 24};
            lv_draw_rect(layer, &dot, &a);
        }
    }

    // The time in the eyes: hours where the left eye was, minutes on the right.
    if (s_digits > 0) {
        const int left = CX - 52, right = CX + 52;
        for (int i = 0; i < 4; i++) {
            const int glyph = s_time[i] >= '0' && s_time[i] <= '9' ? s_time[i] - '0' : 10;
            const int cx = (i < 2 ? left : right) + (i % 2 ? 15 : -15);
            draw_digit(layer, glyph, cx, CY, s_digits);
        }
    }
}

static void update_rain(bool on, uint32_t dt)
{
    // Clear the old positions.
    for (int i = 0; i < s_drop_count; i++) invalidate_box(&s_drops[i].box);
    if (!on) {
        s_drop_count = 0;
        return;
    }
    if (s_drop_count < RAIN_MAX && rnd_range(0, 419) < (int)dt) {
        s_drops[s_drop_count++] = (drop_t){
            .a_mdeg = rnd_range(12, 40) * 1000,
            .side = (int8_t)(rnd_range(0, 1) ? 1 : -1),
        };
    }
    int n = 0;
    for (int i = 0; i < s_drop_count; i++) {
        drop_t d = s_drops[i];
        // Gravity along the circle: faster where the edge is steep.
        int steep = lv_trigo_sin((int16_t)(d.a_mdeg / 1000)) * 1000 >> LV_TRIGO_SHIFT;
        if (steep < 150) steep = 150;
        d.v += (int32_t)(9 * steep * (int)dt / 10000);
        d.a_mdeg += d.v * (int32_t)dt;
        if (d.a_mdeg >= 172000) continue;   // reached the bottom
        const lv_point_t p = drop_point(&d, 0), q = drop_point(&d, 7000);
        d.box = box_around(p, q, 4);
        invalidate_box(&d.box);
        s_drops[n++] = d;
    }
    s_drop_count = n;
}

static void update_frost(bool on, uint32_t now)
{
    if (on && !s_frost_on) {
        for (int i = 0; i < FROST_COUNT; i++) {
            s_frost[i] = (crystal_t){
                .angle = (int16_t)rnd_range(0, 359),
                .size = (uint8_t)rnd_range(3, 7),
                .start = now + (uint32_t)rnd_range(0, 2500),
            };
        }
    }
    if (on || s_frost_on) {
        for (int i = 0; i < FROST_COUNT; i++) {
            const uint32_t t = now - s_frost[i].start;
            if (!on || ((int32_t)t >= 0 && t <= 1800 + 80)) {   // growing, or being wiped
                const lv_point_t o = on_circle(s_frost[i].angle, FROST_R);
                const lv_area_t a = {o.x - 9, o.y - 9, o.x + 9, o.y + 9};
                invalidate_box(&a);
            }
        }
    }
    s_frost_on = on;
}

// ---------- build ----------

lv_obj_t *pet_face_create(void)
{
    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(scr, false);

    s_horizon = glow_create(scr, glow_horizon());
    lv_obj_set_pos(s_horizon, (240 - GLOW_HORIZON_W) / 2, 240 - GLOW_HORIZON_H);
    lv_obj_t *edge_disc_parent = scr;   // the disc sits under the eyes, its arc in the effects layer

    for (int i = 0; i < 2; i++) {
        eye_t *e = &s_eyes[i];
        e->cheek = blob(scr, lv_color_hex(0xff6fa3), LV_RADIUS_CIRCLE);
        e->glow = blob(scr, lv_color_hex(0x3fe6ff), 20);
        lv_obj_set_style_bg_opa(e->glow, LV_OPA_20, 0);
        e->eye = blob(scr, lv_color_hex(0x3fe6ff), 20);
        e->shine = blob(e->eye, lv_color_white(), LV_RADIUS_CIRCLE);
        lv_obj_set_style_bg_opa(e->shine, LV_OPA_80, 0);
        e->lid_top = blob(e->eye, lv_color_black(), 0);
        e->lid_bottom = blob(e->eye, lv_color_black(), LV_RADIUS_CIRCLE);
        lv_obj_set_hidden(e->lid_top, true);
        lv_obj_set_hidden(e->lid_bottom, true);
        lv_obj_set_hidden(e->cheek, true);
    }

    const lv_font_t *fonts[ZZZ_COUNT] = {&lv_font_montserrat_14, &lv_font_montserrat_20, &lv_font_montserrat_28};
    for (int k = 0; k < ZZZ_COUNT; k++) {
        s_zzz[k] = lv_label_create(scr);
        lv_label_set_text(s_zzz[k], "z");
        lv_obj_set_style_text_font(s_zzz[k], fonts[k], 0);
        lv_obj_set_style_text_color(s_zzz[k], lv_color_hex(0x7fb8ff), 0);
        lv_obj_set_hidden(s_zzz[k], true);
    }

    s_fx = lv_obj_create(scr);
    lv_obj_remove_style_all(s_fx);
    lv_obj_set_size(s_fx, 240, 240);
    lv_obj_set_clickable(s_fx, false);
    lv_obj_add_event_cb(s_fx, fx_draw_cb, LV_EVENT_DRAW_MAIN, NULL);
    edge_glow_init(&s_edge, edge_disc_parent, s_fx);
    lv_obj_move_to_index(s_edge.disc, 1);   // just above the horizon, below the eyes

    s_toast = lv_obj_create(scr);
    lv_obj_remove_style_all(s_toast);
    lv_obj_set_size(s_toast, 152, 36);
    lv_obj_set_pos(s_toast, (240 - 152) / 2, 174);
    lv_obj_set_style_radius(s_toast, 14, 0);
    lv_obj_set_style_bg_color(s_toast, lv_color_hex(0x0c1018), 0);
    lv_obj_set_style_bg_opa(s_toast, LV_OPA_80, 0);
    lv_obj_set_style_border_width(s_toast, 1, 0);
    lv_obj_set_style_border_color(s_toast, lv_color_hex(0x1db954), 0);
    lv_obj_set_style_border_opa(s_toast, LV_OPA_80, 0);
    lv_obj_set_scrollable(s_toast, false);
    lv_obj_set_clickable(s_toast, false);
    lv_obj_set_hidden(s_toast, true);

    s_toast_title = lv_label_create(s_toast);
    lv_obj_set_width(s_toast_title, 138);
    lv_label_set_long_mode(s_toast_title, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_font(s_toast_title, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_toast_title, lv_color_white(), 0);
    lv_obj_set_style_text_align(s_toast_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(s_toast_title, LV_ALIGN_TOP_MID, 0, 3);
    lv_label_set_text(s_toast_title, "");

    s_toast_artist = lv_label_create(s_toast);
    lv_obj_set_width(s_toast_artist, 138);
    lv_label_set_long_mode(s_toast_artist, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_font(s_toast_artist, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_toast_artist, lv_color_hex(0x8be9fd), 0);
    lv_obj_set_style_text_align(s_toast_artist, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(s_toast_artist, LV_ALIGN_BOTTOM_MID, 0, -2);
    lv_label_set_text(s_toast_artist, "");

    s_charge = edge_arc(scr, lv_color_hex(0xbff6ff), 4);
    lv_arc_set_rotation(s_charge, 270);

    s_flash = blob(scr, lv_color_hex(0xe6f0ff), 0);
    lv_obj_set_size(s_flash, 240, 240);
    lv_obj_set_hidden(s_flash, true);
    return scr;
}

// ---------- render ----------

static void render_eye(int i, const pet_pose_t *p, bool color_changed)
{
    eye_t *e = &s_eyes[i];
    const int scale = i == 0 ? p->left_scale : p->right_scale;
    const int own = i == 0 ? p->blink_l : p->blink_r;
    const int blink = own == PET_BLINK_SAME ? p->blink : own;
    const int w = p->eye_w * scale / 100;
    const int h_full = p->eye_h * scale / 100;
    int h = h_full * (100 - blink) / 100;
    if (h < 5) h = 5;

    const int cx = CX + (i == 0 ? -p->gap / 2 : p->gap / 2) + p->look_x + p->shake_x;
    const int cy = CY + p->look_y + p->face_y;
    const int x = cx - w / 2;
    const int y = cy - h / 2;
    const int radius = (w < h ? w : h) * 2 / 5;

    const bool size_changed = w != e->r_eye.w || h != e->r_eye.h;
    place(e->glow, &e->r_glow, x - GLOW, y - GLOW, w + 2 * GLOW, h + 2 * GLOW);
    place(e->eye, &e->r_eye, x, y, w, h);
    if (size_changed) {
        lv_obj_set_style_radius(e->eye, radius, 0);
        lv_obj_set_style_radius(e->glow, radius + GLOW, 0);
    }
    if (color_changed) {
        lv_obj_set_style_bg_color(e->eye, s_color, 0);
        lv_obj_set_style_bg_color(e->glow, s_color, 0);
    }

    // Lids are children of the eye: coordinates are relative to it.
    const int top = p->lid_top * h / 100;
    place(e->lid_top, &e->r_top, -2, -2, top > 0 ? w + 4 : 0, top > 0 ? top + 2 : 0);

    const int bottom = p->lid_bottom * h / 100;
    const int bw = w * 3 / 2;
    place(e->lid_bottom, &e->r_bottom, (w - bw) / 2, h - bottom, bottom > 0 ? bw : 0, bottom > 0 ? h * 5 / 4 : 0);

    const int s = w / 6 < 6 ? 6 : w / 6;
    const bool shine = h >= 24 && p->lid_top < 30;
    place(e->shine, &e->r_shine, w / 5, h / 6, shine ? s : 0, shine ? s : 0);

    // Blush under each eye, a bit toward the outside.
    const int show_cheek = p->cheeks >= 8;
    const int chx = cx - 14 + (i == 0 ? -10 : 10);
    const int chy = CY + p->look_y + p->face_y + h_full / 2 + 4;
    place(e->cheek, &e->r_cheek, chx, chy, show_cheek ? 28 : 0, show_cheek ? 12 : 0);
}

static void render_zzz(bool on, uint32_t now)
{
    static bool shown;
    if (on != shown) {
        for (int k = 0; k < ZZZ_COUNT; k++) set_hidden(s_zzz[k], !on);
        shown = on;
    }
    if (!on) return;
    for (int k = 0; k < ZZZ_COUNT; k++) {
        const uint32_t phase = (now + k * (ZZZ_CYCLE / ZZZ_COUNT)) % ZZZ_CYCLE;
        lv_obj_set_pos(s_zzz[k], 158 + (int)(phase * 18 / ZZZ_CYCLE), 86 - (int)(phase * 46 / ZZZ_CYCLE));
        lv_obj_set_style_opa(s_zzz[k], (lv_opa_t)(255 - phase * 255 / ZZZ_CYCLE), 0);
    }
}

static void render_halo(const pet_pose_t *t)
{
    s_halo_color = lv_color_mix(lv_color_hex(t->halo_color), s_halo_color, 100);
    edge_glow_set(&s_edge, t->halo_angle, t->halo_glow * 128 / 1000, s_halo_color);
}

// Dawn, dusk and night as a glow rising from the bottom; heat wavers there.
static void render_horizon(const pet_world_t *w, uint32_t now)
{
    static uint32_t last_color = 1;
    static int last_opa = -1, last_y = -1;
    uint32_t color = 0;
    float a = 0.0f;
    int y = 240 - GLOW_HORIZON_H;
    if (w->weather == WEATHER_HOT) {
        color = 0xff8c3c;
        a = 0.55f;
        y += (int)(lv_trigo_sin((int16_t)((now * 360 / 1400) % 360)) * 4 >> LV_TRIGO_SHIFT) + 2;
    } else if (w->minute_of_day >= 0) {
        const float h = w->minute_of_day / 60.0f;
        if (h >= 5.5f && h < 8.5f) {
            color = 0xff9a5a;
            a = 0.6f * sinf((h - 5.5f) / 3.0f * 3.14159f);
        } else if (h >= 18.0f && h < 21.5f) {
            color = 0xa070ff;
            a = 0.55f * sinf((h - 18.0f) / 3.5f * 3.14159f);
        } else if (h >= 21.5f || h < 5.5f) {
            color = 0x2a3cff;
            a = 0.25f;
        }
    }
    const int opa = (int)(a * 255.0f);
    if (opa != last_opa || color != last_color) {
        glow_set(s_horizon, lv_color_hex(color), (lv_opa_t)opa);
        set_hidden(s_horizon, opa < 3);
        last_opa = opa;
        last_color = color;
    }
    if (y != last_y) {
        lv_obj_set_y(s_horizon, y);
        last_y = y;
    }
}

static void render_fx(const pet_pose_t *t, const pet_world_t *w, uint32_t now, uint32_t dt)
{
    s_now = now;
    update_rain(w->weather == WEATHER_RAIN, dt);
    update_frost(w->weather == WEATHER_COLD, now);

    const bool dots = w->net == NET_DOWN;
    if (dots || s_wifi_dots) {
        const lv_area_t a = {100, 14, 140, 30};
        invalidate_box(&a);
    }
    s_wifi_dots = dots;

    // The time in the eyes.
    static char shown[4];
    bool redraw = t->digits != s_digits;
    s_digits = t->digits;
    if (t->digits > 0) {
        const int m = w->minute_of_day;
        if (m < 0) {
            s_time[0] = s_time[1] = s_time[2] = s_time[3] = '-';
        } else {
            s_time[0] = (char)('0' + m / 60 / 10);
            s_time[1] = (char)('0' + m / 60 % 10);
            s_time[2] = (char)('0' + m % 60 / 10);
            s_time[3] = (char)('0' + m % 10);
        }
        for (int i = 0; i < 4; i++) {
            if (s_time[i] != shown[i]) redraw = true;
            shown[i] = s_time[i];
        }
    }
    if (redraw) {
        const lv_area_t a = {CX - 52 - 36, CY - 32, CX + 52 + 36, CY + 32};
        invalidate_box(&a);
    }
    // The eyes make way for the digits.
    const bool hide = t->digits > 0;
    if (hide != s_eyes_hidden) {
        for (int i = 0; i < 2; i++) {
            set_hidden(s_eyes[i].eye, hide);
            set_hidden(s_eyes[i].glow, hide);
            if (hide) set_hidden(s_eyes[i].cheek, true);
            s_eyes[i].r_eye = s_eyes[i].r_glow = s_eyes[i].r_cheek = (rect_t){0};
        }
        s_eyes_hidden = hide;
    }

    // Track-change toast at the bottom of the companion face.
    if (w->music_seq != 0 && w->music_seq != s_toast_seq &&
        (w->music == MUSIC_TRACK || w->music == MUSIC_PODCAST) && !t->zzz) {
        s_toast_seq = w->music_seq;
        world_music_t m;
        world_get_music(&m);
        if (m.title[0]) {
            const uint32_t col = m.color ? m.color : 0x1db954;
            lv_label_set_text(s_toast_title, m.title);
            lv_label_set_text(s_toast_artist, m.artist[0] ? m.artist : "Spotify");
            lv_obj_set_style_border_color(s_toast, lv_color_hex(col), 0);
            lv_obj_set_style_text_color(s_toast_artist,
                                        lv_color_mix(lv_color_hex(col), lv_color_white(), 160), 0);
            s_toast_start = now ? now : 1;
        }
    }
    int toast_opa = 0;
    if (s_toast_start != 0 && !t->zzz && t->digits == 0 && t->charge == 0) {
        const uint32_t elapsed = now - s_toast_start;
        if (elapsed < 250) toast_opa = (int)(elapsed * 255 / 250);
        else if (elapsed < 4150) toast_opa = 255;
        else if (elapsed < 4500) toast_opa = (int)((4500 - elapsed) * 255 / 350);
        else s_toast_start = 0;
    } else if (t->zzz || t->digits > 0 || t->charge > 0) {
        s_toast_start = 0;
    }
    if (toast_opa != s_toast_opa) {
        s_toast_opa = toast_opa;
        set_hidden(s_toast, toast_opa <= 0);
        if (toast_opa > 0) {
            lv_obj_set_style_bg_opa(s_toast, (lv_opa_t)(toast_opa * 220 / 255), 0);
            lv_obj_set_style_border_opa(s_toast, (lv_opa_t)(toast_opa * 200 / 255), 0);
            lv_obj_set_style_text_opa(s_toast_title, (lv_opa_t)toast_opa, 0);
            lv_obj_set_style_text_opa(s_toast_artist, (lv_opa_t)toast_opa, 0);
        }
    }

    // Hold gauge.
    static int last_charge = -1;
    if (t->charge != last_charge) {
        set_hidden(s_charge, t->charge == 0);
        lv_arc_set_angles(s_charge, 0, (uint32_t)(t->charge * 360 / 100));
        lv_obj_set_style_arc_color(s_charge, lv_color_hex(t->charge >= 100 ? 0x7896ff : 0xbff6ff), LV_PART_INDICATOR);
        last_charge = t->charge;
    }

    // Lightning.
    static int last_flash = -1;
    if (t->screen_flash != last_flash) {
        set_hidden(s_flash, t->screen_flash == 0);
        lv_obj_set_style_bg_opa(s_flash, t->screen_flash, 0);
        last_flash = t->screen_flash;
    }
}

void pet_face_render(const pet_pose_t *t, uint32_t now_ms, const pet_world_t *world)
{
    static uint32_t last_ms;
    const uint32_t dt = last_ms ? now_ms - last_ms : 40;
    last_ms = now_ms;

    bool first = false;
    if (!s_have_pose) {
        s_cur = *t;
        s_color = lv_color_hex(t->color);
        s_halo_color = lv_color_hex(t->halo_color);
        s_have_pose = true;
        first = true;
    }

    // Ease the shape; blink, bounce and shake are already animated by the brain.
    s_cur.eye_w = (int16_t)ease(s_cur.eye_w, t->eye_w);
    s_cur.eye_h = (int16_t)ease(s_cur.eye_h, t->eye_h);
    s_cur.gap = (int16_t)ease(s_cur.gap, t->gap);
    s_cur.look_x = (int16_t)ease(s_cur.look_x, t->look_x);
    s_cur.look_y = (int16_t)ease(s_cur.look_y, t->look_y);
    s_cur.lid_top = (uint8_t)ease(s_cur.lid_top, t->lid_top);
    s_cur.lid_bottom = (uint8_t)ease(s_cur.lid_bottom, t->lid_bottom);
    s_cur.left_scale = (uint8_t)ease(s_cur.left_scale, t->left_scale);
    s_cur.right_scale = (uint8_t)ease(s_cur.right_scale, t->right_scale);
    s_cur.cheeks = (uint8_t)ease(s_cur.cheeks, t->cheeks);
    s_cur.blink = t->blink;
    s_cur.blink_l = t->blink_l;
    s_cur.blink_r = t->blink_r;
    s_cur.face_y = t->face_y;
    s_cur.shake_x = t->shake_x;
    s_cur.zzz = t->zzz;

    // Fade the colour ~35% per frame, then snap the last step.
    const lv_color_t target = lv_color_hex(t->color);
    lv_color_t next = lv_color_mix(target, s_color, 90);
    if (lv_color_eq(next, s_color)) next = target;
    const bool color_changed = first || !lv_color_eq(next, s_color);
    s_color = next;

    render_horizon(world, now_ms);
    render_halo(t);
    render_fx(t, world, now_ms, dt);
    if (!s_eyes_hidden) {
        render_eye(0, &s_cur, color_changed);
        render_eye(1, &s_cur, color_changed);
        if (s_cur.cheeks != s_cheeks) {
            s_cheeks = s_cur.cheeks;
            lv_obj_set_style_bg_opa(s_eyes[0].cheek, s_cheeks, 0);
            lv_obj_set_style_bg_opa(s_eyes[1].cheek, s_cheeks, 0);
        }
    }
    render_zzz(s_cur.zzz, now_ms);
}

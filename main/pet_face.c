// Companion face renderer.
//
// Back to front:
//   - the horizon: a soft glow at the bottom (dawn, dusk, night, heat)
//   - the halo: a glow disc and an arc on the edge, where the sound "comes from"
//   - each eye: a cream pill with a brown pupil, and two black "lids" as children
//     (a top lid that slides down, a bottom ellipse that rises for "^ ^")
//   - a small mouth, and three freckles under each eye
//   - the headphones: they drop on a spring when music plays, in the album's colour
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
#define CY        118
#define TIME_CY   112     // the time, when the eyes turn into it
#define FRECKLES  3
#define PHONES_UP (-230)  // px: headphones parked above the screen
#define TRACK_MS  4500    // how long title and artist stay
#define TRACK_LIFT 24     // px the face moves up to make room for them
#define EASE_PCT  35      // how far the face moves toward its target per frame
#define ZZZ_COUNT 3
#define ZZZ_CYCLE 3000
#define EDGE_R    116     // radius of the halo arc and the hold gauge

#define RAIN_MAX     11
#define RAIN_R       113
#define FROST_COUNT  18
#define FROST_R      112

typedef struct { int16_t x, y, w, h; } rect_t;

typedef struct {
    lv_obj_t *eye, *lid_top, *lid_bottom, *pupil, *shine, *cheek;
    lv_obj_t *freckle[FRECKLES];
    rect_t r_eye, r_top, r_bottom, r_pupil, r_shine, r_cheek;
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
static lv_obj_t *s_mouth, *s_band[BAND_SLICES], *s_pompom[2];
static rect_t s_r_mouth, s_r_band[BAND_SLICES], s_r_pompom[2];
static lv_obj_t *s_title, *s_artist;
static uint32_t s_track_seq, s_track_start;
static int s_track_opa = -1;
static int s_lift;                               // px, eased
static int32_t s_phones_y = PHONES_UP * 256;     // spring, x256
static int32_t s_phones_v;
static lv_color_t s_phones_color;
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
            draw_digit(layer, glyph, cx, TIME_CY, s_digits);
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

static lv_obj_t *track_label(lv_obj_t *parent, const lv_font_t *font, int y, int w)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_width(l, w);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(l, lv_font_get_line_height(font));
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_white(), 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(l, (240 - w) / 2, y);
    lv_label_set_text(l, "");
    lv_obj_set_hidden(l, true);
    return l;
}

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
        e->cheek = blob(scr, lv_color_black(), 0);
        lv_obj_set_style_bg_opa(e->cheek, LV_OPA_TRANSP, 0);
        for (int k = 0; k < FRECKLES; k++) {
            e->freckle[k] = blob(e->cheek, lv_color_hex(0xf08a6c), LV_RADIUS_CIRCLE);
            lv_obj_set_size(e->freckle[k], 5, 5);
            lv_obj_set_pos(e->freckle[k], k * 7, k == 1 ? 0 : 4);
        }
        e->eye = blob(scr, lv_color_hex(0xffe7bd), 20);
        e->pupil = blob(e->eye, lv_color_hex(0x5b3423), LV_RADIUS_CIRCLE);
        e->shine = blob(e->eye, lv_color_hex(0xfff6e2), LV_RADIUS_CIRCLE);
        e->lid_top = blob(e->eye, lv_color_black(), 0);
        e->lid_bottom = blob(e->eye, lv_color_black(), LV_RADIUS_CIRCLE);
        lv_obj_set_hidden(e->lid_top, true);
        lv_obj_set_hidden(e->lid_bottom, true);
        lv_obj_set_hidden(e->cheek, true);
    }

    s_mouth = lv_arc_create(scr);
    lv_obj_remove_style(s_mouth, NULL, LV_PART_KNOB);
    lv_obj_set_clickable(s_mouth, false);
    lv_obj_set_style_arc_opa(s_mouth, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_arc_width(s_mouth, 4, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(s_mouth, true, LV_PART_INDICATOR);
    lv_arc_set_bg_angles(s_mouth, 0, 360);

    for (int i = 0; i < BAND_SLICES; i++) s_band[i] = glow_create(scr, glow_band(i));
    for (int i = 0; i < 2; i++) s_pompom[i] = glow_create(scr, glow_pompom());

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

    s_title = track_label(scr, &lv_font_montserrat_20, 172, 170);
    s_artist = track_label(scr, &lv_font_montserrat_14, 198, 130);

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
    const int cy = CY - s_lift + p->look_y + p->face_y;
    const int x = cx - w / 2;
    const int y = cy - h / 2;
    const int radius = (w < h ? w : h) / 2;

    const bool size_changed = w != e->r_eye.w || h != e->r_eye.h;
    place(e->eye, &e->r_eye, x, y, w, h);
    if (size_changed) lv_obj_set_style_radius(e->eye, radius, 0);
    if (color_changed) lv_obj_set_style_bg_color(e->eye, s_color, 0);

    // Lids are children of the eye: coordinates are relative to it.
    const int top = p->lid_top * h / 100;
    place(e->lid_top, &e->r_top, -2, -2, top > 0 ? w + 4 : 0, top > 0 ? top + 2 : 0);

    const int bottom = p->lid_bottom * h / 100;
    const int bw = w * 3 / 2;
    place(e->lid_bottom, &e->r_bottom, (w - bw) / 2, h - bottom, bottom > 0 ? bw : 0, bottom > 0 ? h * 5 / 4 : 0);

    // The pupil leads the gaze a little; it hides behind a smiling eye.
    const bool open = h >= 24 && p->lid_bottom < 30;
    const int pw = w * 13 / 20, ph = h_full * 3 / 5;
    const int px = (w - pw) / 2 + p->look_x / 4, py = (h - ph) / 2 + 3 + p->look_y / 4;
    place(e->pupil, &e->r_pupil, px, py, open ? pw : 0, open ? ph : 0);
    const bool shine = open && p->lid_top < 30;
    place(e->shine, &e->r_shine, px + pw / 5, py + ph / 6, shine ? 8 : 0, shine ? 8 : 0);

    // Freckles, a bit toward the outside.
    place(e->cheek, &e->r_cheek, cx - 9 + (i == 0 ? -16 : 16), cy + 29, 19, 9);
}

// The mouth is a piece of a circle: its angles and size make the expression.
static void render_mouth(const pet_pose_t *p, bool color_changed)
{
    static int last = -1;
    static const struct { uint8_t size; int16_t from, to; int8_t dy; } k_mouths[] = {
        [PET_MOUTH_SMILE] = {18, 40, 140, 22},
        [PET_MOUTH_GRIN]  = {26, 25, 155, 20},
        [PET_MOUTH_OH]    = {14, 0, 360, 33},
        [PET_MOUTH_POUT]  = {20, 225, 315, 34},
    };
    const int m = p->mouth <= PET_MOUTH_POUT ? p->mouth : PET_MOUTH_SMILE;
    const int size = k_mouths[m].size;
    if (m != last) {
        lv_arc_set_angles(s_mouth, (uint32_t)k_mouths[m].from, (uint32_t)k_mouths[m].to);
        last = m;
    }
    if (color_changed) lv_obj_set_style_arc_color(s_mouth, s_color, LV_PART_INDICATOR);
    place(s_mouth, &s_r_mouth, CX - size / 2 + p->look_x + p->shake_x,
          CY - s_lift + p->look_y + p->face_y + k_mouths[m].dy, size, size);
}

// ---------- headphones ----------

// Album colours can be nearly black: lift them so they still read on the screen.
static lv_color_t readable(uint32_t rgb)
{
    int r = (rgb >> 16) & 0xff, g = (rgb >> 8) & 0xff, b = rgb & 0xff;
    const int top = LV_MAX(r, LV_MAX(g, b));
    if (top < 24) return lv_color_hex(0xe2603f);
    if (top < 190) {
        r = r * 190 / top;
        g = g * 190 / top;
        b = b * 190 / top;
    }
    return lv_color_make((uint8_t)r, (uint8_t)g, (uint8_t)b);
}

static void render_headphones(const pet_pose_t *t, const pet_world_t *w)
{
    static bool tinted;
    const bool on = t->headphones && t->digits == 0;
    const int32_t target = on ? 0 : PHONES_UP * 256;
    for (int k = 0; k < 2; k++) {   // two spring steps per frame
        s_phones_v += (target - s_phones_y) * 3 / 100;
        s_phones_v = s_phones_v * 8 / 10;
        s_phones_y += s_phones_v;
    }
    if (LV_ABS(target - s_phones_y) < 256 && LV_ABS(s_phones_v) < 64) {
        s_phones_y = target;
        s_phones_v = 0;
    }

    const lv_color_t want = readable(w->music_color ? w->music_color : 0x1db954);
    lv_color_t c = tinted ? lv_color_mix(want, s_phones_color, 60) : want;
    if (tinted && lv_color_eq(c, s_phones_color)) c = want;
    if (on && (!tinted || !lv_color_eq(c, s_phones_color))) {
        s_phones_color = c;
        tinted = true;
        for (int i = 0; i < BAND_SLICES; i++) glow_set(s_band[i], c, LV_OPA_COVER);
        glow_set(s_pompom[0], c, LV_OPA_COVER);
        glow_set(s_pompom[1], c, LV_OPA_COVER);
    }

    const int y = s_phones_y / 256 - s_lift + t->face_y;
    const bool visible = tinted && s_phones_y > (PHONES_UP + 12) * 256;
    const int x = s_cur.look_x / 2 + t->shake_x;
    for (int i = 0; i < BAND_SLICES; i++) {
        const glow_slice_t *b = &k_band_slices[i];
        place(s_band[i], &s_r_band[i], CX - BAND_W / 2 + b->x + x, 23 + b->y + y, visible ? b->w : 0, visible ? b->h : 0);
    }
    for (int i = 0; i < 2; i++) {
        // The side it leans to dips a little.
        const int dip = (i == 0 ? -s_cur.look_x : s_cur.look_x) / 4;
        place(s_pompom[i], &s_r_pompom[i], CX + (i == 0 ? -88 : 88) - POMPOM_W / 2 + x,
              CY + 4 - POMPOM_H / 2 + y + dip, visible ? POMPOM_W : 0, visible ? POMPOM_H : 0);
    }
}

// ---------- title and artist ----------

bool pet_face_show_track(void)
{
    world_music_t m;
    world_get_music(&m);
    if (m.state == MUSIC_NONE || !m.title[0]) return false;
    lv_label_set_text(s_title, m.title);
    lv_label_set_text(s_artist, m.artist[0] ? m.artist : "Spotify");
    lv_obj_set_style_text_color(s_artist, lv_color_mix(readable(m.color ? m.color : 0x1db954), lv_color_white(), 150), 0);
    s_track_start = s_now ? s_now : 1;
    return true;
}

static void render_track(const pet_pose_t *t, const pet_world_t *w)
{
    const bool busy = t->zzz || t->digits > 0 || t->charge > 0;
    if (w->music_seq != 0 && w->music_seq != s_track_seq && !busy &&
        (w->music == MUSIC_TRACK || w->music == MUSIC_PODCAST)) {
        s_track_seq = w->music_seq;
        pet_face_show_track();
    }
    int opa = 0;
    if (busy) s_track_start = 0;
    if (s_track_start != 0) {
        const uint32_t e = s_now - s_track_start;
        if (e < 250) opa = (int)(e * 255 / 250);
        else if (e < TRACK_MS - 350) opa = 255;
        else if (e < TRACK_MS) opa = (int)((TRACK_MS - e) * 255 / 350);
        else s_track_start = 0;
    }
    if (opa != s_track_opa) {
        s_track_opa = opa;
        set_hidden(s_title, opa <= 0);
        set_hidden(s_artist, opa <= 0);
        lv_obj_set_style_text_opa(s_title, (lv_opa_t)opa, 0);
        lv_obj_set_style_text_opa(s_artist, (lv_opa_t)opa, 0);
    }
    s_lift = ease(s_lift, s_track_start != 0 ? TRACK_LIFT : 0);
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
        const lv_area_t a = {CX - 52 - 36, TIME_CY - 32, CX + 52 + 36, TIME_CY + 32};
        invalidate_box(&a);
    }
    // The eyes make way for the digits.
    const bool hide = t->digits > 0;
    if (hide != s_eyes_hidden) {
        for (int i = 0; i < 2; i++) {
            set_hidden(s_eyes[i].eye, hide);
            set_hidden(s_eyes[i].cheek, hide);
        }
        set_hidden(s_mouth, hide);
        s_eyes_hidden = hide;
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
    s_cur.mouth = t->mouth;

    // Fade the colour ~35% per frame, then snap the last step.
    const lv_color_t target = lv_color_hex(t->color);
    lv_color_t next = lv_color_mix(target, s_color, 90);
    if (lv_color_eq(next, s_color)) next = target;
    const bool color_changed = first || !lv_color_eq(next, s_color);
    s_color = next;

    render_horizon(world, now_ms);
    render_halo(t);
    render_fx(t, world, now_ms, dt);
    render_track(t, world);
    render_headphones(t, world);
    if (!s_eyes_hidden) {
        render_eye(0, &s_cur, color_changed);
        render_eye(1, &s_cur, color_changed);
        render_mouth(&s_cur, color_changed);
        if (s_cur.cheeks != s_cheeks || first) {
            s_cheeks = s_cur.cheeks;
            const lv_opa_t opa = (lv_opa_t)(120 + s_cheeks * 135 / 255);
            for (int i = 0; i < 2; i++) {
                for (int k = 0; k < FRECKLES; k++) lv_obj_set_style_bg_opa(s_eyes[i].freckle[k], opa, 0);
            }
        }
    }
    render_zzz(s_cur.zzz, now_ms);
}

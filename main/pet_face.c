// Companion face renderer.
//
// Each eye is a glowing rounded rectangle with two black "lids" as children
// (children are clipped to their parent):
//   - a top lid that slides down: sleepy or grumpy eyes
//   - a big bottom ellipse that rises: the happy "^ ^" crescent
// Only objects whose geometry or colour actually changed are touched, so LVGL
// redraws as little as possible.
#include "pet_face.h"

#include <stdlib.h>

#define CX        120
#define CY        112
#define EASE_PCT  35      // how far the face moves toward its target per frame
#define GLOW      7       // px of halo around each eye
#define ZZZ_COUNT 3
#define ZZZ_CYCLE 3000

typedef struct { int16_t x, y, w, h; } rect_t;

typedef struct {
    lv_obj_t *glow, *eye, *lid_top, *lid_bottom, *shine, *cheek;
    rect_t r_glow, r_eye, r_top, r_bottom, r_shine, r_cheek;
} eye_t;

static eye_t s_eyes[2];
static lv_obj_t *s_zzz[ZZZ_COUNT];
static pet_pose_t s_cur;
static lv_color_t s_color;
static uint8_t s_cheeks = 255;   // force the first update
static bool s_have_pose;

// ---------- helpers ----------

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

// ---------- build ----------

lv_obj_t *pet_face_create(void)
{
    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(scr, false);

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
    return scr;
}

// ---------- render ----------

static void render_eye(int i, const pet_pose_t *p, bool color_changed)
{
    eye_t *e = &s_eyes[i];
    const int scale = i == 0 ? p->left_scale : p->right_scale;
    const int w = p->eye_w * scale / 100;
    const int h_full = p->eye_h * scale / 100;
    int h = h_full * (100 - p->blink) / 100;
    if (h < 5) h = 5;

    const int cx = CX + (i == 0 ? -p->gap / 2 : p->gap / 2) + p->look_x;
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
        for (int k = 0; k < ZZZ_COUNT; k++) lv_obj_set_hidden(s_zzz[k], !on);
        shown = on;
    }
    if (!on) return;
    for (int k = 0; k < ZZZ_COUNT; k++) {
        const uint32_t phase = (now + k * (ZZZ_CYCLE / ZZZ_COUNT)) % ZZZ_CYCLE;
        lv_obj_set_pos(s_zzz[k], 158 + (int)(phase * 18 / ZZZ_CYCLE), 86 - (int)(phase * 46 / ZZZ_CYCLE));
        lv_obj_set_style_opa(s_zzz[k], (lv_opa_t)(255 - phase * 255 / ZZZ_CYCLE), 0);
    }
}

void pet_face_render(const pet_pose_t *t, uint32_t now_ms)
{
    bool first = false;
    if (!s_have_pose) {
        s_cur = *t;
        s_color = lv_color_hex(t->color);
        s_have_pose = true;
        first = true;
    }

    // Ease the shape; blink and bounce are already animated by the brain.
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
    s_cur.face_y = t->face_y;
    s_cur.zzz = t->zzz;

    // Fade the colour ~35% per frame, then snap the last step.
    const lv_color_t target = lv_color_hex(t->color);
    lv_color_t next = lv_color_mix(target, s_color, 90);
    if (lv_color_eq(next, s_color)) next = target;
    const bool color_changed = first || !lv_color_eq(next, s_color);
    s_color = next;

    render_eye(0, &s_cur, color_changed);
    render_eye(1, &s_cur, color_changed);

    if (s_cur.cheeks != s_cheeks) {
        s_cheeks = s_cur.cheeks;
        lv_obj_set_style_bg_opa(s_eyes[0].cheek, s_cheeks, 0);
        lv_obj_set_style_bg_opa(s_eyes[1].cheek, s_cheeks, 0);
    }
    render_zzz(s_cur.zzz, now_ms);
}

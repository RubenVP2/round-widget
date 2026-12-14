#include "faces.h"

#include <math.h>
#include <stdlib.h>

#include "esp_random.h"
#include "esp_timer.h"
#include "glow.h"
#include "world.h"

#define C 120   // screen centre

// ---------- shared ----------

static lv_obj_t *new_screen(void)
{
    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(scr, false);
    return scr;
}

static lv_obj_t *circle(lv_obj_t *parent, int size, uint32_t color, lv_opa_t opa)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(o, opa, 0);
    lv_obj_set_size(o, size, size);
    lv_obj_set_clickable(o, false);
    lv_obj_set_scrollable(o, false);
    return o;
}

static void center_at(lv_obj_t *o, int x, int y, int size)
{
    lv_obj_set_pos(o, x - size / 2, y - size / 2);
}

static lv_obj_t *full_canvas(lv_obj_t *parent, lv_event_cb_t draw)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, 240, 240);
    lv_obj_set_clickable(o, false);
    lv_obj_add_event_cb(o, draw, LV_EVENT_DRAW_MAIN, NULL);
    return o;
}

// A point on a circle; angle in degrees, 0 = top, clockwise.
static lv_point_t on_circle(int cx, int cy, int angle, int r)
{
    angle = ((angle % 360) + 360) % 360;
    return (lv_point_t){
        .x = cx + (lv_trigo_sin((int16_t)angle) * r >> LV_TRIGO_SHIFT),
        .y = cy - (lv_trigo_cos((int16_t)angle) * r >> LV_TRIGO_SHIFT),
    };
}

// The glow on the edge where the sound "comes from": a soft disc and a short arc.
typedef struct {
    lv_obj_t *disc, *arc;
    lv_color_t color;
    int angle, opa;
} edge_glow_t;

static void edge_glow_create(edge_glow_t *g, lv_obj_t *parent)
{
    g->disc = glow_create(parent, glow_disc());
    g->arc = lv_arc_create(parent);
    lv_obj_set_size(g->arc, 232, 232);
    lv_obj_center(g->arc);
    lv_obj_remove_style(g->arc, NULL, LV_PART_KNOB);
    lv_obj_set_clickable(g->arc, false);
    lv_obj_set_style_arc_opa(g->arc, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_arc_width(g->arc, 4, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(g->arc, true, LV_PART_INDICATOR);
    lv_arc_set_bg_angles(g->arc, 0, 360);
    lv_arc_set_angles(g->arc, 0, 60);
    lv_obj_set_hidden(g->disc, true);
    lv_obj_set_hidden(g->arc, true);
    g->angle = -1;
    g->opa = 0;
    g->color = lv_color_hex(0x3fe6ff);
}

static void edge_glow_update(edge_glow_t *g, const hearing_t *h, int strength_pct)
{
    g->color = lv_color_mix(lv_color_hex(hear_kind_color(h->kind)), g->color, h->kind == HEAR_SILENCE ? 0 : 100);
    const int opa = h->glow * 128 * strength_pct / 100 / 1000;
    if (opa < 3) {
        if (g->opa != 0) {
            lv_obj_set_hidden(g->disc, true);
            lv_obj_set_hidden(g->arc, true);
            g->opa = 0;
        }
        return;
    }
    if (g->opa == 0) {
        lv_obj_set_hidden(g->disc, false);
        lv_obj_set_hidden(g->arc, false);
    }
    if (h->angle != g->angle) {
        const lv_point_t p = on_circle(C, C, h->angle, 120);
        center_at(g->disc, p.x, p.y, GLOW_DISC_SIZE);
        lv_arc_set_rotation(g->arc, (uint32_t)((h->angle - 120 + 720) % 360));
        g->angle = h->angle;
    }
    glow_set(g->disc, g->color, (lv_opa_t)opa);
    lv_obj_set_style_arc_color(g->arc, g->color, LV_PART_INDICATOR);
    lv_obj_set_style_arc_opa(g->arc, (lv_opa_t)LV_MIN(255, opa * 2), LV_PART_INDICATOR);
    g->opa = opa;
}

// ---------- halo ----------

#define SEGMENTS 48

static lv_obj_t *s_halo_ring, *s_halo_dot;
static edge_glow_t s_halo_glow;
static uint8_t s_seg_band[SEGMENTS];
static lv_color_t s_seg_color[SEGMENTS];
static uint16_t s_seg_level[SEGMENTS];
static lv_area_t s_seg_box[SEGMENTS];       // screen area of each segment
static lv_area_t s_octant_box[8];           // 6 segments each: what gets invalidated
static lv_image_dsc_t s_seg_img[SEGMENTS];   // each segment's shape, computed once (A8)

#define REDRAW_STEP 40   // a level must move this much (of 1000) to be redrawn

static bool overlaps(const lv_area_t *a, const lv_area_t *b)
{
    return a->x1 <= b->x2 && b->x1 <= a->x2 && a->y1 <= b->y2 && b->y1 <= a->y2;
}

static void grow(lv_area_t *a, lv_point_t p)
{
    a->x1 = LV_MIN(a->x1, p.x);
    a->y1 = LV_MIN(a->y1, p.y);
    a->x2 = LV_MAX(a->x2, p.x);
    a->y2 = LV_MAX(a->y2, p.y);
}

static void halo_draw_cb(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    const lv_area_t *clip = &layer->_clip_area;
    lv_draw_image_dsc_t d;
    lv_draw_image_dsc_init(&d);
    d.recolor_opa = LV_OPA_COVER;
    for (int s = 0; s < SEGMENTS; s++) {
        if (!overlaps(&s_seg_box[s], clip) || !s_seg_img[s].data) continue;   // called once per strip
        d.src = &s_seg_img[s];
        d.recolor = s_seg_color[s];
        d.opa = (lv_opa_t)(64 + s_seg_level[s] * 191 / 1000);
        lv_draw_image(layer, &d, &s_seg_box[s]);
    }
}

// One segment as an alpha image: a bright outer band and a fainter, wider inner one,
// with anti-aliased edges. Unscaled A8 images are drawn as a tinted mask: cheap.
static void make_segment(int s, int th)
{
    const lv_area_t *b = &s_seg_box[s];
    const int w = lv_area_get_width(b), h = lv_area_get_height(b);
    uint8_t *px = malloc((size_t)w * h);
    if (!px) return;
    const float half = 3.4f;   // degrees each side of the centre
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            const float dx = b->x1 + x + 0.5f - C, dy = b->y1 + y + 0.5f - C;
            const float r = sqrtf(dx * dx + dy * dy);
            float a = atan2f(dx, -dy) * 57.2958f - (float)th;
            while (a > 180.0f) a -= 360.0f;
            while (a < -180.0f) a += 360.0f;
            float k = (half - fabsf(a)) * r * 0.01745f + 0.5f;     // across the sides, in pixels
            k = k < 0.0f ? 0.0f : k > 1.0f ? 1.0f : k;
            float rad = r < 110.0f ? 0.42f : 1.0f;                  // inner band fainter
            const float in = r - 92.0f + 0.5f, out = 117.0f - r + 0.5f;
            rad *= in < 0.0f ? 0.0f : in > 1.0f ? 1.0f : in;
            rad *= out < 0.0f ? 0.0f : out > 1.0f ? 1.0f : out;
            px[y * w + x] = (uint8_t)(k * rad * 255.0f);
        }
    }
    s_seg_img[s] = (lv_image_dsc_t){
        .header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_A8, .w = (uint32_t)w, .h = (uint32_t)h,
                   .stride = (uint32_t)w},
        .data_size = (uint32_t)(w * h),
        .data = px,
    };
}

lv_obj_t *face_halo_create(void)
{
    lv_obj_t *scr = new_screen();
    // Lows at the bottom, highs at the top, mirrored on both sides; pink to cyan.
    for (int s = 0; s < SEGMENTS; s++) {
        const int th = (s * 360 + 180) / SEGMENTS;
        const int u = th <= 180 ? (180 - th) * 1000 / 180 : (th - 180) * 1000 / 180;   // 0 bottom, 1000 top
        s_seg_band[s] = (uint8_t)LV_MIN(23, u * 24 / 1000);
        s_seg_color[s] = lv_color_mix(lv_color_hex(0x3fe6ff), lv_color_hex(0xff4f8b), (uint8_t)(u * 255 / 1000));
        // Bounding box of the annular sector, a little padded.
        lv_area_t *b = &s_seg_box[s];
        const lv_point_t p0 = on_circle(C, C, th - 4, 92);
        *b = (lv_area_t){p0.x, p0.y, p0.x, p0.y};
        for (int a = th - 4; a <= th + 4; a += 4) {
            grow(b, on_circle(C, C, a, 92));
            grow(b, on_circle(C, C, a, 117));
        }
        b->x1 -= 2;
        b->y1 -= 2;
        b->x2 += 2;
        b->y2 += 2;
        lv_area_t *o = &s_octant_box[s / 6];
        if (s % 6 == 0) {
            *o = *b;
        } else {
            grow(o, (lv_point_t){b->x1, b->y1});
            grow(o, (lv_point_t){b->x2, b->y2});
        }
        make_segment(s, th);
    }
    s_halo_ring = full_canvas(scr, halo_draw_cb);
    edge_glow_create(&s_halo_glow, scr);
    s_halo_dot = circle(scr, 6, 0x3fe6ff, LV_OPA_30);
    center_at(s_halo_dot, C, C, 6);
    return scr;
}

void face_halo_update(const hearing_t *h, const uint16_t *bands, uint32_t now)
{
    // Redraw only the eighths of the ring that changed visibly.
    for (int o = 0; o < 8; o++) {
        bool changed = false;
        for (int s = o * 6; s < o * 6 + 6; s++) {
            const uint16_t v = bands[s_seg_band[s]];
            if (abs((int)v - (int)s_seg_level[s]) >= REDRAW_STEP || (v == 0 && s_seg_level[s] != 0)) {
                s_seg_level[s] = v;
                changed = true;
            }
        }
        if (changed) lv_obj_invalidate_area(s_halo_ring, &s_octant_box[o]);
    }
    edge_glow_update(&s_halo_glow, h, 80);
    // The centre breathes slowly.
    const int br = 64 + (lv_trigo_sin((int16_t)((now * 360 / 5655) % 360)) * 51 >> LV_TRIGO_SHIFT);
    lv_obj_set_style_bg_opa(s_halo_dot, (lv_opa_t)br, 0);
}

// ---------- giant eye ----------

#define IRIS   GLOW_IRIS_SIZE
#define FIBERS 24   // one per band: each skewed line costs a per-pixel mask

static lv_obj_t *s_ball, *s_iris, *s_ring, *s_pupil, *s_fibers, *s_lid_top, *s_lid_bottom;
static struct {
    int x_x16, y_x16, tx, ty, pupil_x16, open_x100;
    uint32_t next, blink;
    uint16_t fiber[FIBERS];
} s_eye;

static int rnd(int lo, int hi)
{
    return lo + (int)(esp_random() % (uint32_t)(hi - lo + 1));
}

// Fibers of the iris, from the pupil to the rim, lit by the spectrum.
static void eye_draw_cb(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(s_fibers, &a);
    const int cx = (a.x1 + a.x2 + 1) / 2, cy = (a.y1 + a.y2 + 1) / 2;
    const int pr = s_eye.pupil_x16 / 16;
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.width = 2;
    d.color = lv_color_hex(0x9ff6ff);
    const lv_area_t *clip = &layer->_clip_area;
    for (int k = 0; k < FIBERS; k++) {
        const int v = s_eye.fiber[k];
        const int ang = k * 360 / FIBERS;
        const lv_point_t p = on_circle(cx, cy, ang, pr + 3), q = on_circle(cx, cy, ang, IRIS / 2 - 5 - v * 6 / 1000);
        const lv_area_t box = {LV_MIN(p.x, q.x) - 2, LV_MIN(p.y, q.y) - 2, LV_MAX(p.x, q.x) + 2, LV_MAX(p.y, q.y) + 2};
        if (!overlaps(&box, clip)) continue;
        d.opa = (lv_opa_t)(31 + v * 178 / 1000);
        d.p1.x = p.x;
        d.p1.y = p.y;
        d.p2.x = q.x;
        d.p2.y = q.y;
        lv_draw_line(layer, &d);
    }
}

lv_obj_t *face_eye_create(void)
{
    lv_obj_t *scr = new_screen();
    // The ball itself is transparent: the iris image fades to near black at its rim.
    s_ball = circle(scr, IRIS, 0x000000, LV_OPA_TRANSP);
    s_iris = glow_create(s_ball, glow_iris());
    glow_set(s_iris, lv_color_hex(0x1fb8cc), LV_OPA_COVER);
    lv_obj_set_pos(s_iris, 0, 0);
    s_fibers = lv_obj_create(s_ball);
    lv_obj_remove_style_all(s_fibers);
    lv_obj_set_size(s_fibers, IRIS, IRIS);
    lv_obj_set_clickable(s_fibers, false);
    lv_obj_add_event_cb(s_fibers, eye_draw_cb, LV_EVENT_DRAW_MAIN, NULL);
    // A gold ring hugs the pupil.
    s_ring = circle(s_ball, 60, 0xffcf5a, LV_OPA_TRANSP);
    lv_obj_set_style_border_color(s_ring, lv_color_hex(0xffcf5a), 0);
    lv_obj_set_style_border_width(s_ring, 6, 0);
    lv_obj_set_style_border_opa(s_ring, LV_OPA_70, 0);
    s_pupil = circle(s_ball, 40, 0x000000, LV_OPA_COVER);
    lv_obj_t *shine = circle(s_ball, 18, 0xffffff, 217);
    lv_obj_set_pos(shine, IRIS / 2 - 24 - 9, IRIS / 2 - 28 - 9);
    shine = circle(s_ball, 7, 0xffffff, 217);
    lv_obj_set_pos(shine, IRIS / 2 + 18 - 3, IRIS / 2 + 20 - 3);
    // Lids: two huge black discs whose edges are the curved lid lines.
    s_lid_top = circle(scr, 400, 0x000000, LV_OPA_COVER);
    s_lid_bottom = circle(scr, 400, 0x000000, LV_OPA_COVER);
    s_eye.pupil_x16 = 20 * 16;
    s_eye.open_x100 = 100;
    s_eye.x_x16 = s_eye.y_x16 = 0;
    return scr;
}

void face_eye_update(const hearing_t *h, const uint16_t *bands, uint32_t now)
{
    // Wander, blink now and then; jump toward a new sound.
    if ((int32_t)(now - s_eye.next) >= 0) {
        s_eye.tx = rnd(-16, 16);
        s_eye.ty = rnd(-12, 12);
        s_eye.next = now + (uint32_t)rnd(900, 2600);
        if (rnd(0, 3) == 0) s_eye.blink = now;
    }
    if (h->onset) {
        const lv_point_t p = on_circle(0, 0, h->angle, 18);
        s_eye.tx = p.x;
        s_eye.ty = p.y * 14 / 18;
        s_eye.next = now + 1500;
    }
    // Settle fast: a moving eye redraws half the screen.
    s_eye.x_x16 += (s_eye.tx * 16 - s_eye.x_x16) * 45 / 100;
    s_eye.y_x16 += (s_eye.ty * 16 - s_eye.y_x16) * 45 / 100;
    s_eye.pupil_x16 += ((20 * 16 + h->level * 16 * 36 / 1000) - s_eye.pupil_x16) / 4;
    const int ex = C + s_eye.x_x16 / 16, ey = C + s_eye.y_x16 / 16, pr = s_eye.pupil_x16 / 16;

    center_at(s_ball, ex, ey, IRIS);
    lv_obj_set_size(s_pupil, pr * 2, pr * 2);
    lv_obj_set_pos(s_pupil, IRIS / 2 - pr, IRIS / 2 - pr);
    lv_obj_set_size(s_ring, pr * 2 + 12, pr * 2 + 12);
    lv_obj_set_pos(s_ring, IRIS / 2 - pr - 6, IRIS / 2 - pr - 6);

    bool lit = false;
    for (int k = 0; k < FIBERS; k++) {
        const uint16_t v = bands[k];
        if (abs((int)v - (int)s_eye.fiber[k]) >= REDRAW_STEP || (v == 0 && s_eye.fiber[k] != 0)) {
            s_eye.fiber[k] = v;
            lit = true;
        }
    }
    if (lit) lv_obj_invalidate(s_fibers);

    // Lids: half closed after a quiet while, a quick blink now and then.
    int open = h->avg < 40 && h->level < 60 ? 62 : 100;
    const uint32_t bt = now - s_eye.blink;
    if (bt < 180) open = open * abs(90 - (int)bt) / 90;
    s_eye.open_x100 += (open - s_eye.open_x100) / 2;
    const int o = s_eye.open_x100;
    const int top_mid = C - 69 * o / 100, bottom_mid = C + 70 * o / 100;
    // The background is black too: a lid only needs drawing where it covers the ball.
    lv_obj_set_hidden(s_lid_top, top_mid <= ey - IRIS / 2);
    lv_obj_set_hidden(s_lid_bottom, bottom_mid >= ey + IRIS / 2);
    lv_obj_set_pos(s_lid_top, C - 200, top_mid - 400);
    lv_obj_set_pos(s_lid_bottom, C - 200, bottom_mid);
}

// ---------- orbit clock ----------

#define COMET 16

static lv_obj_t *s_ring_h, *s_ring_m, *s_hour, *s_hour_glow, *s_min, *s_min_glow, *s_label;
static lv_obj_t *s_comet[COMET];

static lv_obj_t *ring(lv_obj_t *parent, int size)
{
    lv_obj_t *o = circle(parent, size, 0x3fe6ff, LV_OPA_TRANSP);
    lv_obj_set_style_border_color(o, lv_color_hex(0x3fe6ff), 0);
    lv_obj_set_style_border_opa(o, 46, 0);
    lv_obj_set_style_border_width(o, 1, 0);
    center_at(o, C, C, size);
    return o;
}

lv_obj_t *face_clock_create(void)
{
    lv_obj_t *scr = new_screen();
    s_ring_h = ring(scr, 192);
    s_ring_m = ring(scr, 140);
    s_hour_glow = glow_create(scr, glow_dot());
    glow_set(s_hour_glow, lv_color_hex(0xffd23f), LV_OPA_60);
    s_hour = circle(scr, 14, 0xffd23f, LV_OPA_COVER);
    s_min_glow = glow_create(scr, glow_dot());
    glow_set(s_min_glow, lv_color_hex(0x3fe6ff), LV_OPA_50);
    s_min = circle(scr, 10, 0x3fe6ff, LV_OPA_COVER);
    for (int i = 0; i < COMET; i++) {
        const int size = LV_MAX(2, 5 * (20 - i) / 20);
        s_comet[i] = circle(scr, size, 0xffffff, (lv_opa_t)((COMET - i) * 230 / COMET));
    }
    s_label = lv_label_create(scr);
    lv_obj_set_style_text_font(s_label, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(s_label, lv_color_white(), 0);
    lv_obj_set_style_text_opa(s_label, 140, 0);
    lv_label_set_text(s_label, "--:--");
    lv_obj_center(s_label);
    return scr;
}

void face_clock_update(const hearing_t *h, uint32_t now)
{
    // The orbits thicken with the sound.
    static int last_w = -1;
    const int w = 1 + h->level / 400;
    if (w != last_w) {
        lv_obj_set_style_border_width(s_ring_h, w, 0);
        lv_obj_set_style_border_width(s_ring_m, w, 0);
        last_w = w;
    }

    int hh, mm, ss;
    const bool known = world_time(&hh, &mm, &ss);
    // Milliseconds within the current second, so the comet glides.
    static int last_ss = -1;
    static uint32_t second_start;
    if (!known) {
        const uint32_t up = now / 1000;
        ss = (int)(up % 60);
    }
    if (ss != last_ss) {
        second_start = now;
        last_ss = ss;
    }
    const int ms = (int)LV_MIN(999u, now - second_start);
    const int sec_mdeg = (ss * 1000 + ms) * 6;   // millidegrees

    for (int i = 0; i < COMET; i++) {
        const int a = (sec_mdeg - i * 420 + 360000) % 360000 / 1000;
        const lv_point_t p = on_circle(C, C, a, 114);
        const int size = lv_obj_get_width(s_comet[i]);
        center_at(s_comet[i], p.x, p.y, size);
    }

    static int last_min = -2;
    const int minute = known ? hh * 60 + mm : -1;
    if (minute != last_min) {
        last_min = minute;
        if (known) {
            lv_label_set_text_fmt(s_label, "%02d:%02d", hh, mm);
            const lv_point_t ph = on_circle(C, C, (hh % 12) * 30 + mm / 2, 96);
            const lv_point_t pm = on_circle(C, C, mm * 6, 70);
            center_at(s_hour, ph.x, ph.y, 14);
            center_at(s_hour_glow, ph.x, ph.y, GLOW_DOT_SIZE);
            center_at(s_min, pm.x, pm.y, 10);
            center_at(s_min_glow, pm.x, pm.y, GLOW_DOT_SIZE);
        } else {
            lv_label_set_text(s_label, "--:--");
        }
        const bool hide = !known;
        lv_obj_t *dots[] = {s_hour, s_hour_glow, s_min, s_min_glow};
        for (int i = 0; i < 4; i++) {
            if (hide) lv_obj_set_hidden(dots[i], true);
            else lv_obj_set_hidden(dots[i], false);
        }
    }
}

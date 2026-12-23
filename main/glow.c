// Soft glows, stored in Flash (.rodata) as 8-bit alpha (A8) images.
// LVGL draws an unscaled A8 image as a mask filled with the image's recolor
// colour: no blur at run time, just one blend per pixel.
#include "glow.h"

#include "glow_data.h"

#define A8_IMG(w_px, h_px, buf)                                                    \
    {                                                                              \
        .header = {                                                                \
            .magic = LV_IMAGE_HEADER_MAGIC,                                        \
            .cf = LV_COLOR_FORMAT_A8,                                              \
            .w = (uint32_t)(w_px),                                                 \
            .h = (uint32_t)(h_px),                                                 \
            .stride = (uint32_t)(w_px),                                            \
        },                                                                         \
        .data_size = (uint32_t)sizeof(buf),                                        \
        .data = (buf),                                                             \
    }

static const lv_image_dsc_t s_disc = A8_IMG(GLOW_DISC_SIZE, GLOW_DISC_SIZE, k_glow_disc_px);
static const lv_image_dsc_t s_pompom = A8_IMG(POMPOM_W, POMPOM_H, k_pompom_px);

// The band is a thin arch: most of its 192x88 picture is empty, yet would be
// blended at every step of the dance. Five tight windows on the same pixels
// cover the arch with less than half of the area.
const glow_slice_t k_band_slices[BAND_SLICES] = {
    {1, 34, 23, 54}, {24, 13, 24, 44}, {48, 0, 96, 29}, {144, 13, 24, 44}, {168, 34, 23, 54},
};
#define BAND_IMG(x_px, y_px, w_px, h_px)                                           \
    {                                                                              \
        .header = {                                                                \
            .magic = LV_IMAGE_HEADER_MAGIC,                                        \
            .cf = LV_COLOR_FORMAT_A8,                                              \
            .w = (w_px),                                                           \
            .h = (h_px),                                                           \
            .stride = BAND_W,                                                      \
        },                                                                         \
        .data_size = BAND_W * (h_px),   /* LVGL wants stride x h, reads only w */  \
        .data = k_band_px + (y_px) * BAND_W + (x_px),                              \
    }
static const lv_image_dsc_t s_band[BAND_SLICES] = {
    BAND_IMG(1, 34, 23, 54), BAND_IMG(24, 13, 24, 44), BAND_IMG(48, 0, 96, 29),
    BAND_IMG(144, 13, 24, 44), BAND_IMG(168, 34, 23, 54),
};
static const lv_image_dsc_t s_horizon = A8_IMG(GLOW_HORIZON_W, GLOW_HORIZON_H, k_glow_horizon_px);

bool glow_init(void)
{
    return true;
}

const lv_image_dsc_t *glow_disc(void) { return &s_disc; }
const lv_image_dsc_t *glow_pompom(void) { return &s_pompom; }
const lv_image_dsc_t *glow_band(int slice) { return &s_band[slice]; }
const lv_image_dsc_t *glow_horizon(void) { return &s_horizon; }

lv_obj_t *glow_create(lv_obj_t *parent, const lv_image_dsc_t *src)
{
    lv_obj_t *img = lv_image_create(parent);
    lv_image_set_src(img, src);
    lv_obj_set_style_image_recolor_opa(img, LV_OPA_COVER, 0);
    lv_obj_set_style_image_recolor(img, lv_color_white(), 0);
    lv_obj_set_style_image_opa(img, LV_OPA_TRANSP, 0);
    lv_obj_set_clickable(img, false);
    lv_obj_set_ignore_layout(img, true);
    return img;
}

void glow_set(lv_obj_t *img, lv_color_t color, lv_opa_t opa)
{
    lv_obj_set_style_image_recolor(img, color, 0);
    lv_obj_set_style_image_opa(img, opa, 0);
}

// ---------- edge glow ----------

#define EDGE_C      120
#define EDGE_R      116   // outer radius of the arc
#define EDGE_W      4
#define EDGE_HALF   30    // degrees each side

static lv_point_t edge_point(int angle, int r)
{
    angle = ((angle % 360) + 360) % 360;
    return (lv_point_t){
        .x = EDGE_C + (lv_trigo_sin((int16_t)angle) * r >> LV_TRIGO_SHIFT),
        .y = EDGE_C - (lv_trigo_cos((int16_t)angle) * r >> LV_TRIGO_SHIFT),
    };
}

static lv_area_t edge_box(int angle)
{
    lv_point_t p = edge_point(angle, EDGE_R);
    lv_area_t a = {p.x, p.y, p.x, p.y};
    for (int d = -EDGE_HALF; d <= EDGE_HALF; d += 10) {
        for (int r = EDGE_R - EDGE_W - 1; r <= EDGE_R; r += EDGE_W + 1) {
            p = edge_point(angle + d, r);
            a.x1 = LV_MIN(a.x1, p.x);
            a.y1 = LV_MIN(a.y1, p.y);
            a.x2 = LV_MAX(a.x2, p.x);
            a.y2 = LV_MAX(a.y2, p.y);
        }
    }
    lv_area_increase(&a, 4, 4);
    return a;
}

void edge_glow_init(edge_glow_t *g, lv_obj_t *parent, lv_obj_t *host)
{
    *g = (edge_glow_t){
        .disc = glow_create(parent, glow_disc()),
        .host = host,
        .color = lv_color_hex(0xffe7bd),
        .angle = -1,
    };
    lv_obj_set_hidden(g->disc, true);
}

void edge_glow_set(edge_glow_t *g, int angle, int opa, lv_color_t color)
{
    if (opa < 4) opa = 0;
    // Tiny changes are not worth a redraw.
    if (angle == g->angle && lv_color_eq(color, g->color) && LV_ABS(opa - g->opa) < 4 && (opa == 0) == (g->opa == 0)) return;

    if (g->opa > 0) lv_obj_invalidate_area(g->host, &g->box);
    if (opa == 0) {
        if (g->opa > 0) lv_obj_set_hidden(g->disc, true);
        g->opa = 0;
        return;
    }
    if (g->opa == 0) lv_obj_set_hidden(g->disc, false);
    if (angle != g->angle) {
        const lv_point_t c = edge_point(angle, 120);
        lv_obj_set_pos(g->disc, c.x - GLOW_DISC_SIZE / 2, c.y - GLOW_DISC_SIZE / 2);
        g->box = edge_box(angle);
    }
    glow_set(g->disc, color, (lv_opa_t)opa);
    g->angle = angle;
    g->opa = opa;
    g->color = color;
    lv_obj_invalidate_area(g->host, &g->box);
}

void edge_glow_draw(const edge_glow_t *g, lv_layer_t *layer)
{
    if (g->opa == 0) return;
    const lv_area_t *clip = &layer->_clip_area;
    if (g->box.x2 < clip->x1 || g->box.x1 > clip->x2 || g->box.y2 < clip->y1 || g->box.y1 > clip->y2) return;
    lv_draw_arc_dsc_t d;
    lv_draw_arc_dsc_init(&d);
    d.center.x = EDGE_C;
    d.center.y = EDGE_C;
    d.radius = EDGE_R;
    d.width = EDGE_W;
    d.rounded = 1;
    d.color = g->color;
    d.opa = (lv_opa_t)LV_MIN(255, g->opa * 2);
    d.start_angle = (g->angle - EDGE_HALF - 90 + 720) % 360;   // LVGL: 0 = 3 o'clock
    d.end_angle = (g->angle + EDGE_HALF - 90 + 720) % 360;
    lv_draw_arc(layer, &d);
}

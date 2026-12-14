// Soft glows, computed once at boot as 8-bit alpha (A8) images.
// LVGL draws an unscaled A8 image as a mask filled with the image's recolor
// colour: no blur at run time, just one blend per pixel.
#include "glow.h"

#include <math.h>
#include <stdlib.h>

#include "esp_log.h"

static lv_image_dsc_t s_disc, s_dot, s_horizon, s_iris;

typedef enum { PROFILE_GLOW, PROFILE_IRIS } profile_t;

// Alpha 0..1 at normalised distance d from the centre.
static float profile(profile_t p, float d)
{
    if (p == PROFILE_IRIS) {
        // Bright near the pupil, a darker band, a deep rim (tinted, 15 % of the
        // iris colour reads as the dark teal of the white of the eye), then a
        // one-pixel anti-aliased edge.
        if (d < 0.30f) return 1.0f;
        if (d < 0.75f) return 1.0f - (d - 0.30f) / 0.45f * 0.58f;
        if (d < 0.985f) return 0.42f - (d - 0.75f) / 0.235f * 0.27f;
        if (d < 1.0f) return 0.15f * (1.0f - d) / 0.015f;
        return 0.0f;
    }
    const float k = d < 1.0f ? 1.0f - d : 0.0f;
    return k * k;
}

// The profile inside an ellipse of radii rx, ry centred at cx, cy.
static bool make_profile(lv_image_dsc_t *img, profile_t prof, int w, int h, float cx, float cy, float rx, float ry)
{
    uint8_t *px = malloc((size_t)w * h);
    if (!px) return false;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            const float dx = (x + 0.5f - cx) / rx, dy = (y + 0.5f - cy) / ry;
            px[y * w + x] = (uint8_t)(profile(prof, sqrtf(dx * dx + dy * dy)) * 255.0f);
        }
    }
    *img = (lv_image_dsc_t){
        .header = {
            .magic = LV_IMAGE_HEADER_MAGIC,
            .cf = LV_COLOR_FORMAT_A8,
            .w = (uint32_t)w,
            .h = (uint32_t)h,
            .stride = (uint32_t)w,
        },
        .data_size = (uint32_t)(w * h),
        .data = px,
    };
    return true;
}

static bool make(lv_image_dsc_t *img, int w, int h, float cx, float cy, float rx, float ry)
{
    return make_profile(img, PROFILE_GLOW, w, h, cx, cy, rx, ry);
}

bool glow_init(void)
{
    bool ok = make(&s_disc, GLOW_DISC_SIZE, GLOW_DISC_SIZE, GLOW_DISC_SIZE / 2.0f, GLOW_DISC_SIZE / 2.0f,
                   GLOW_DISC_SIZE / 2.0f, GLOW_DISC_SIZE / 2.0f);
    ok &= make(&s_dot, GLOW_DOT_SIZE, GLOW_DOT_SIZE, GLOW_DOT_SIZE / 2.0f, GLOW_DOT_SIZE / 2.0f,
               GLOW_DOT_SIZE / 2.0f, GLOW_DOT_SIZE / 2.0f);
    // The horizon: half an ellipse rising from below the bottom edge.
    ok &= make(&s_horizon, GLOW_HORIZON_W, GLOW_HORIZON_H, GLOW_HORIZON_W / 2.0f, GLOW_HORIZON_H * 1.35f,
               GLOW_HORIZON_W * 0.55f, GLOW_HORIZON_H * 1.35f);
    ok &= make_profile(&s_iris, PROFILE_IRIS, GLOW_IRIS_SIZE, GLOW_IRIS_SIZE, GLOW_IRIS_SIZE / 2.0f,
                       GLOW_IRIS_SIZE / 2.0f, GLOW_IRIS_SIZE / 2.0f, GLOW_IRIS_SIZE / 2.0f);
    if (!ok) ESP_LOGE("glow", "out of memory");
    return ok;
}

const lv_image_dsc_t *glow_disc(void) { return &s_disc; }
const lv_image_dsc_t *glow_dot(void) { return &s_dot; }
const lv_image_dsc_t *glow_horizon(void) { return &s_horizon; }
const lv_image_dsc_t *glow_iris(void) { return &s_iris; }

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

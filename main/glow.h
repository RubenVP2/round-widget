// Soft glows and the headphones: precomputed alpha images, tinted at draw time.
#pragma once

#include <stdbool.h>
#include "lvgl.h"

#define GLOW_DISC_SIZE    112   // the edge glow that follows the sound
#define GLOW_HORIZON_W    200   // dawn, dusk, night, heat at the bottom of the screen
#define GLOW_HORIZON_H    64
#define POMPOM_W          50    // headphones: one pompom...
#define POMPOM_H          54
#define BAND_W            192   // ...and the band over the head
#define BAND_H            88
#define BAND_SLICES       5     // the band is drawn in pieces, see glow.c

typedef struct { int16_t x, y, w, h; } glow_slice_t;
extern const glow_slice_t k_band_slices[BAND_SLICES];   // inside the BAND_W x BAND_H box

// Call once before creating the companion.
bool glow_init(void);

const lv_image_dsc_t *glow_disc(void);
const lv_image_dsc_t *glow_horizon(void);
const lv_image_dsc_t *glow_pompom(void);
const lv_image_dsc_t *glow_band(int slice);

// An image object showing `src`, invisible until glow_set gives it an opacity.
lv_obj_t *glow_create(lv_obj_t *parent, const lv_image_dsc_t *src);
void glow_set(lv_obj_t *img, lv_color_t color, lv_opa_t opa);

// The glow on the edge where the sound "comes from": a soft disc (an image
// object) and a short bright arc drawn by hand inside `host`'s draw callback,
// so that a moving arc only redraws its own small area.
typedef struct {
    lv_obj_t *disc;
    lv_obj_t *host;      // full-screen object at 0,0 whose draw callback calls edge_glow_draw
    lv_color_t color;
    int angle, opa;      // as shown; opa 0 = hidden
    lv_area_t box;       // area of the arc as last drawn
} edge_glow_t;

void edge_glow_init(edge_glow_t *g, lv_obj_t *parent, lv_obj_t *host);
// angle: degrees, 0 = top, clockwise. opa: 0..255 for the disc, the arc is twice as strong.
void edge_glow_set(edge_glow_t *g, int angle, int opa, lv_color_t color);
void edge_glow_draw(const edge_glow_t *g, lv_layer_t *layer);

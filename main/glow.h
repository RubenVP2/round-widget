// Soft glows shared by the faces: precomputed alpha images, tinted at draw time.
#pragma once

#include <stdbool.h>
#include "lvgl.h"

#define GLOW_DISC_SIZE    112   // the edge glow that follows the sound
#define GLOW_DOT_SIZE     28    // around small bright dots
#define GLOW_HORIZON_W    200   // dawn, dusk, night, heat at the bottom of the screen
#define GLOW_HORIZON_H    64
#define GLOW_IRIS_SIZE    160   // the giant eye's iris

// Build the images (~52 KB). Call once before creating any face.
bool glow_init(void);

const lv_image_dsc_t *glow_disc(void);
const lv_image_dsc_t *glow_dot(void);
const lv_image_dsc_t *glow_horizon(void);
const lv_image_dsc_t *glow_iris(void);

// An image object showing `src`, invisible until glow_set gives it an opacity.
lv_obj_t *glow_create(lv_obj_t *parent, const lv_image_dsc_t *src);
void glow_set(lv_obj_t *img, lv_color_t color, lv_opa_t opa);

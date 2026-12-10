// Draws the companion's face from a pet_pose_t, easing smoothly from one pose
// to the next. Call everything with the display lock held.
#pragma once

#include <stdint.h>
#include "lvgl.h"
#include "pet_brain.h"

// Build the face on a new screen and return it.
lv_obj_t *pet_face_create(void);

// Move the face one frame toward `target`.
void pet_face_render(const pet_pose_t *target, uint32_t now_ms);

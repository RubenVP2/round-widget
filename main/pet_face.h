// Draws the companion's face from a pet_pose_t, easing smoothly from one pose
// to the next, with the world around it (time of day, weather, network).
// Call everything with the display lock held.
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "lvgl.h"
#include "pet_brain.h"

// Build the face on a new screen and return it. glow_init() must have run.
lv_obj_t *pet_face_create(void);

// Move the face one frame toward `target`.
void pet_face_render(const pet_pose_t *target, uint32_t now_ms, const pet_world_t *world);

// Show title and artist for a few seconds. False if no track is known.
bool pet_face_show_track(void);

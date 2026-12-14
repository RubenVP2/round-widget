// The ambient faces: they listen to the room without the creature.
//   halo  - a ring of 48 segments lit by the spectrum, and the glow that follows the sound
//   eye   - one giant eye: the pupil widens with the volume, the iris lights up by band
//   clock - hour and minute as two stars on their orbits, the seconds a comet on the edge
// Call everything with the display lock held. glow_init() must have run.
#pragma once

#include <stdint.h>
#include "hearing.h"
#include "lvgl.h"

lv_obj_t *face_halo_create(void);
void face_halo_update(const hearing_t *h, const uint16_t *bands, uint32_t now_ms);

lv_obj_t *face_eye_create(void);
void face_eye_update(const hearing_t *h, const uint16_t *bands, uint32_t now_ms);

lv_obj_t *face_clock_create(void);
void face_clock_update(const hearing_t *h, uint32_t now_ms);

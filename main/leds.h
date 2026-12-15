#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

// Drive the WS2812B LEDs and switch them off right away.
esp_err_t leds_init(void);

// Show a 0xRRGGBB colour, scaled by the configured brightness.
// Does nothing when the LEDs are configured "always off" or overridden.
void leds_set(uint32_t rgb);

// Manual override for testing (raw 0xRRGGBB). enabled=false returns to mood control.
void leds_set_override(bool enabled, uint32_t rgb);
void leds_get_state(bool *override_on, uint32_t *rgb);

#pragma once

#include <stdint.h>

#include "esp_err.h"

// Drive the WS2812B LEDs and switch them off right away.
esp_err_t leds_init(void);

// Show a 0xRRGGBB colour, scaled by the configured brightness.
// Does nothing when the LEDs are configured "always off".
void leds_set(uint32_t rgb);

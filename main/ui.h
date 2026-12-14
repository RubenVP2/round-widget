#pragma once

// All functions must be called with the display lock held.

// Build every face and show the companion.
void ui_init(void);

// Button actions.
void ui_click(void);         // pet the companion, or go back to it from another face
void ui_double_click(void);  // next face
void ui_hold_start(void);    // button held: the companion purrs, a gauge fills
void ui_hold_end(void);      // let go before the gauge is full
void ui_long_press(void);    // gauge full: companion goes to sleep / wakes up

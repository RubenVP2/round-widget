#pragma once

// All functions must be called with the display lock held.

// Build every face and show the companion.
void ui_init(void);

// Button actions.
void ui_click(void);         // pet the companion, or go back to it from another face
void ui_double_click(void);  // next face
void ui_long_press(void);    // companion goes to sleep / wakes up

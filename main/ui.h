#pragma once

#include <stdbool.h>

// Build every face. Call with the display lock held.
void ui_init(void);

// Show the next face. Call with the display lock held.
void ui_next_face(void);

// Turn automatic face rotation on or off; returns the new state.
// Call with the display lock held.
bool ui_toggle_auto_rotate(void);

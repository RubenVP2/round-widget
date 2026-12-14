// What the companion knows about the world around it: the time of day, the
// weather, the network. Until Wi-Fi is coded, everything comes from the serial
// console (USB), which also triggers scenes for testing. Type "help".
#pragma once

#include <stdbool.h>
#include "pet_brain.h"

typedef enum {
    WORLD_REQ_NONE,
    WORLD_REQ_SNEEZE,
    WORLD_REQ_YAWN,
    WORLD_REQ_CLOCK,
    WORLD_REQ_SLEEP,
    WORLD_REQ_NEXT_FACE,
} world_request_t;

// Start the console task.
void world_init(void);

void world_get(pet_world_t *out);

// Local time, false while unknown.
bool world_time(int *hour, int *minute, int *second);

// One pending console request, or WORLD_REQ_NONE.
world_request_t world_take_request(void);

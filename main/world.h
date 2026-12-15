// What the companion knows about the world around it: the time of day, the
// weather, the network.
#pragma once

#include <stdbool.h>
#include "pet_brain.h"

void world_get(pet_world_t *out);

// Local time, false while unknown.
bool world_time(int *hour, int *minute, int *second);

bool world_set_time(int hour, int minute, int second);
bool world_set_weather_name(const char *name);
bool world_set_net_name(const char *name);

const char *world_weather_name(void);
const char *world_net_name(void);

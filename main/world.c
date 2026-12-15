#include "world.h"

#include <stddef.h>
#include <string.h>

#include "esp_timer.h"
#include "freertos/FreeRTOS.h"

static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static int64_t s_time_base_s = -1;   // seconds since midnight at s_time_set_us
static int64_t s_time_set_us;
static volatile pet_weather_t s_weather = WEATHER_CLEAR;
static volatile pet_net_t s_net = NET_NONE;

static const char *const k_weather[] = {"clear", "rain", "cold", "hot", "storm"};
static const char *const k_net[] = {"none", "up", "down"};

static int find(const char *word, const char *const *names, int n)
{
    if (!word) return -1;
    for (int i = 0; i < n; i++) {
        if (strcmp(word, names[i]) == 0) return i;
    }
    return -1;
}

bool world_time(int *hour, int *minute, int *second)
{
    portENTER_CRITICAL(&s_lock);
    const int64_t base = s_time_base_s;
    const int64_t set_us = s_time_set_us;
    portEXIT_CRITICAL(&s_lock);

    if (base < 0) return false;
    const int64_t s = (base + (esp_timer_get_time() - set_us) / 1000000) % 86400;
    if (hour) *hour = (int)(s / 3600);
    if (minute) *minute = (int)(s / 60 % 60);
    if (second) *second = (int)(s % 60);
    return true;
}

bool world_set_time(int hour, int minute, int second)
{
    if (hour < 0 || hour >= 24 || minute < 0 || minute >= 60 || second < 0 || second >= 60) {
        return false;
    }
    const int64_t now_us = esp_timer_get_time();
    const int64_t base = (int64_t)hour * 3600 + minute * 60 + second;
    portENTER_CRITICAL(&s_lock);
    s_time_set_us = now_us;
    s_time_base_s = base;
    portEXIT_CRITICAL(&s_lock);
    return true;
}

bool world_set_weather_name(const char *name)
{
    const int w = find(name, k_weather, (int)(sizeof(k_weather) / sizeof(k_weather[0])));
    if (w < 0) return false;
    s_weather = (pet_weather_t)w;
    return true;
}

bool world_set_net_name(const char *name)
{
    const int n = find(name, k_net, (int)(sizeof(k_net) / sizeof(k_net[0])));
    if (n < 0) return false;
    s_net = (pet_net_t)n;
    return true;
}

const char *world_weather_name(void)
{
    return k_weather[s_weather];
}

const char *world_net_name(void)
{
    return k_net[s_net];
}

void world_get(pet_world_t *out)
{
    int h, m;
    out->minute_of_day = world_time(&h, &m, NULL) ? h * 60 + m : -1;
    out->weather = s_weather;
    out->net = s_net;
}

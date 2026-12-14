#include "world.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "world";

static volatile int64_t s_time_base_s = -1;   // seconds since midnight at s_time_set_us
static volatile int64_t s_time_set_us;
static volatile pet_weather_t s_weather = WEATHER_CLEAR;
static volatile pet_net_t s_net = NET_NONE;
static volatile world_request_t s_request;

static const char *k_weather[] = {"clear", "rain", "cold", "hot", "storm"};
static const char *k_net[] = {"none", "up", "down"};

bool world_time(int *hour, int *minute, int *second)
{
    if (s_time_base_s < 0) return false;
    const int64_t s = (s_time_base_s + (esp_timer_get_time() - s_time_set_us) / 1000000) % 86400;
    if (hour) *hour = (int)(s / 3600);
    if (minute) *minute = (int)(s / 60 % 60);
    if (second) *second = (int)(s % 60);
    return true;
}

void world_get(pet_world_t *out)
{
    int h, m;
    out->minute_of_day = world_time(&h, &m, NULL) ? h * 60 + m : -1;
    out->weather = s_weather;
    out->net = s_net;
}

world_request_t world_take_request(void)
{
    const world_request_t r = s_request;
    s_request = WORLD_REQ_NONE;
    return r;
}

static int find(const char *word, const char *const *names, int n)
{
    for (int i = 0; i < n; i++) {
        if (strcmp(word, names[i]) == 0) return i;
    }
    return -1;
}

static void print_help(void)
{
    printf("commands:\n"
           "  time HH:MM[:SS]                    set the clock\n"
           "  weather clear|rain|cold|hot|storm\n"
           "  net none|up|down                   Wi-Fi state (none = not set up)\n"
           "  sneeze | yawn | clock | sleep      play a scene\n"
           "  face                               next face, like a double click\n"
           "  status\n");
}

static void print_status(void)
{
    int h, m, s;
    if (world_time(&h, &m, &s)) printf("time %02d:%02d:%02d", h, m, s);
    else printf("time unknown");
    printf(", weather %s, net %s\n", k_weather[s_weather], k_net[s_net]);
}

static void run(char *line)
{
    char *cmd = strtok(line, " \t");
    char *arg = strtok(NULL, " \t");
    if (!cmd) return;
    if (strcmp(cmd, "time") == 0 && arg) {
        int h = 0, m = 0, s = 0;
        if (sscanf(arg, "%d:%d:%d", &h, &m, &s) >= 2 && h >= 0 && h < 24 && m >= 0 && m < 60 && s >= 0 && s < 60) {
            s_time_set_us = esp_timer_get_time();
            s_time_base_s = h * 3600 + m * 60 + s;
            print_status();
        } else {
            printf("time HH:MM\n");
        }
    } else if (strcmp(cmd, "weather") == 0 && arg) {
        const int w = find(arg, k_weather, 5);
        if (w >= 0) s_weather = (pet_weather_t)w;
        print_status();
    } else if (strcmp(cmd, "net") == 0 && arg) {
        const int n = find(arg, k_net, 3);
        if (n >= 0) s_net = (pet_net_t)n;
        print_status();
    } else if (strcmp(cmd, "sneeze") == 0) {
        s_request = WORLD_REQ_SNEEZE;
    } else if (strcmp(cmd, "yawn") == 0) {
        s_request = WORLD_REQ_YAWN;
    } else if (strcmp(cmd, "clock") == 0) {
        s_request = WORLD_REQ_CLOCK;
    } else if (strcmp(cmd, "sleep") == 0) {
        s_request = WORLD_REQ_SLEEP;
    } else if (strcmp(cmd, "face") == 0) {
        s_request = WORLD_REQ_NEXT_FACE;
    } else if (strcmp(cmd, "status") == 0) {
        print_status();
    } else {
        print_help();
    }
}

static void console_task(void *arg)
{
    char line[64];
    int len = 0;
    for (;;) {
        uint8_t c;
        if (usb_serial_jtag_read_bytes(&c, 1, portMAX_DELAY) != 1) continue;
        if (c == '\r' || c == '\n') {
            if (len > 0) {
                line[len] = 0;
                run(line);
                fflush(stdout);
            }
            len = 0;
        } else if (len < (int)sizeof(line) - 1) {
            line[len++] = (char)c;
        }
    }
}

void world_init(void)
{
    usb_serial_jtag_driver_config_t cfg = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
    if (usb_serial_jtag_driver_install(&cfg) != ESP_OK) {
        ESP_LOGE(TAG, "console unavailable");
        return;
    }
    usb_serial_jtag_vfs_use_driver();   // printf and logs go through the driver too
    xTaskCreate(console_task, "console", 3072, NULL, 2, NULL);
    ESP_LOGI(TAG, "console ready, type help");
}

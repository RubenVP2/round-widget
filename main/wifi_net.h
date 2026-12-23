// Wi-Fi STA manager with NVS credential storage and exponential-backoff reconnect.
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

typedef struct {
    bool configured;
    bool connected;
    char ssid[33];
    char ip[16];
    int8_t rssi;
} wifi_net_status_t;

esp_err_t wifi_net_init(void);
esp_err_t wifi_net_set_creds(const char *ssid, const char *password);
esp_err_t wifi_net_clear_creds(void);
bool wifi_net_is_connected(void);
void wifi_net_get_status(wifi_net_status_t *out);

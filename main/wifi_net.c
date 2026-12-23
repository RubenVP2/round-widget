#include "wifi_net.h"

#include <stdio.h>
#include <string.h>

#include "esp_check.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "nvs.h"
#include "world.h"

static const char *TAG = "wifi_net";

#define NVS_NS_WIFI "rw_wifi"

static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static bool s_inited;
static bool s_started;
static bool s_want_connect;
static wifi_net_status_t s_status;
static char s_pass[65];
static esp_timer_handle_t s_reconn_timer;
static uint32_t s_backoff_ms = 2000;

static void schedule_reconnect(void)
{
    if (!s_reconn_timer || !s_want_connect) return;
    esp_timer_stop(s_reconn_timer);
    esp_timer_start_once(s_reconn_timer, (uint64_t)s_backoff_ms * 1000ULL);
    if (s_backoff_ms < 30000) {
        s_backoff_ms *= 2;
        if (s_backoff_ms > 30000) s_backoff_ms = 30000;
    }
}

static void reconn_timer_cb(void *arg)
{
    (void)arg;
    if (s_started && s_want_connect) {
        esp_wifi_connect();
    }
}

static void apply_sta_config(const char *ssid, const char *pass)
{
    wifi_config_t cfg = {0};
    snprintf((char *)cfg.sta.ssid, sizeof(cfg.sta.ssid), "%s", ssid);
    if (pass && pass[0]) {
        snprintf((char *)cfg.sta.password, sizeof(cfg.sta.password), "%s", pass);
        cfg.sta.threshold.authmode = WIFI_AUTH_WPA_PSK;
    } else {
        cfg.sta.threshold.authmode = WIFI_AUTH_OPEN;
    }
    cfg.sta.pmf_cfg.capable = true;
    cfg.sta.pmf_cfg.required = false;
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &cfg));
}

static void on_wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT) {
        if (id == WIFI_EVENT_STA_START) {
            if (s_want_connect) esp_wifi_connect();
        } else if (id == WIFI_EVENT_STA_DISCONNECTED) {
            portENTER_CRITICAL(&s_lock);
            s_status.connected = false;
            s_status.ip[0] = '\0';
            s_status.rssi = 0;
            portEXIT_CRITICAL(&s_lock);
            if (s_want_connect) {
                world_set_net_name("down");
                schedule_reconnect();
            } else {
                world_set_net_name("none");
            }
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *ev = (const ip_event_got_ip_t *)data;
        char ip_buf[16] = {0};
        snprintf(ip_buf, sizeof(ip_buf), IPSTR, IP2STR(&ev->ip_info.ip));

        wifi_ap_record_t ap = {0};
        int8_t rssi = 0;
        if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) rssi = ap.rssi;

        portENTER_CRITICAL(&s_lock);
        s_status.connected = true;
        snprintf(s_status.ip, sizeof(s_status.ip), "%s", ip_buf);
        s_status.rssi = rssi;
        portEXIT_CRITICAL(&s_lock);

        s_backoff_ms = 2000;
        if (s_reconn_timer) esp_timer_stop(s_reconn_timer);
        world_set_net_name("up");
        ESP_LOGI(TAG, "connected (%s)", ip_buf);
    }
}

static bool load_nvs_creds(char *ssid, size_t ssid_sz, char *pass, size_t pass_sz)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS_WIFI, NVS_READONLY, &h) != ESP_OK) return false;
    size_t l1 = ssid_sz;
    const esp_err_t e1 = nvs_get_str(h, "ssid", ssid, &l1);
    size_t l2 = pass_sz;
    if (nvs_get_str(h, "pass", pass, &l2) != ESP_OK) pass[0] = '\0';
    nvs_close(h);
    return e1 == ESP_OK && ssid[0] != '\0';
}

esp_err_t wifi_net_init(void)
{
    if (s_inited) return ESP_OK;

    ESP_RETURN_ON_ERROR(esp_netif_init(), TAG, "netif");
    esp_err_t err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return err;
    esp_netif_create_default_wifi_sta();

    const wifi_init_config_t init_cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_RETURN_ON_ERROR(esp_wifi_init(&init_cfg), TAG, "wifi init");
    ESP_RETURN_ON_ERROR(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_wifi_event, NULL, NULL),
                        TAG, "wifi handler");
    ESP_RETURN_ON_ERROR(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_wifi_event, NULL, NULL),
                        TAG, "ip handler");

    const esp_timer_create_args_t targs = {.callback = reconn_timer_cb, .name = "wifi_reconn"};
    ESP_RETURN_ON_ERROR(esp_timer_create(&targs, &s_reconn_timer), TAG, "timer");

    char ssid[33] = {0};
    if (load_nvs_creds(ssid, sizeof(ssid), s_pass, sizeof(s_pass))) {
        portENTER_CRITICAL(&s_lock);
        s_status.configured = true;
        snprintf(s_status.ssid, sizeof(s_status.ssid), "%s", ssid);
        portEXIT_CRITICAL(&s_lock);

        s_want_connect = true;
        apply_sta_config(ssid, s_pass);
        ESP_RETURN_ON_ERROR(esp_wifi_start(), TAG, "wifi start");
        s_started = true;
        world_set_net_name("down");
        ESP_LOGI(TAG, "connecting to %s", ssid);
    } else {
        world_set_net_name("none");
        ESP_LOGI(TAG, "not configured (run: wifi set <ssid> <pass>)");
    }

    s_inited = true;
    return ESP_OK;
}

esp_err_t wifi_net_set_creds(const char *ssid, const char *password)
{
    if (!s_inited) return ESP_ERR_INVALID_STATE;
    if (!ssid || !ssid[0] || strlen(ssid) > 32) return ESP_ERR_INVALID_ARG;
    const char *pass = password ? password : "";
    if (strlen(pass) > 64) return ESP_ERR_INVALID_ARG;

    nvs_handle_t h;
    ESP_RETURN_ON_ERROR(nvs_open(NVS_NS_WIFI, NVS_READWRITE, &h), TAG, "nvs open");
    esp_err_t err = nvs_set_str(h, "ssid", ssid);
    if (err == ESP_OK) err = nvs_set_str(h, "pass", pass);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    if (err != ESP_OK) return err;

    if (s_reconn_timer) esp_timer_stop(s_reconn_timer);
    s_backoff_ms = 2000;
    s_want_connect = true;

    portENTER_CRITICAL(&s_lock);
    s_status.configured = true;
    s_status.connected = false;
    s_status.ip[0] = '\0';
    s_status.rssi = 0;
    snprintf(s_status.ssid, sizeof(s_status.ssid), "%s", ssid);
    snprintf(s_pass, sizeof(s_pass), "%s", pass);
    portEXIT_CRITICAL(&s_lock);

    if (s_started) {
        esp_wifi_disconnect();
        apply_sta_config(ssid, pass);
        esp_wifi_connect();
    } else {
        apply_sta_config(ssid, pass);
        ESP_RETURN_ON_ERROR(esp_wifi_start(), TAG, "wifi start");
        s_started = true;
    }
    world_set_net_name("down");
    return ESP_OK;
}

esp_err_t wifi_net_clear_creds(void)
{
    if (!s_inited) return ESP_ERR_INVALID_STATE;
    if (s_reconn_timer) esp_timer_stop(s_reconn_timer);
    s_want_connect = false;

    nvs_handle_t h;
    if (nvs_open(NVS_NS_WIFI, NVS_READWRITE, &h) == ESP_OK) {
        nvs_erase_all(h);
        nvs_commit(h);
        nvs_close(h);
    }

    if (s_started) {
        esp_wifi_disconnect();
        esp_wifi_stop();
        s_started = false;
    }

    portENTER_CRITICAL(&s_lock);
    memset(&s_status, 0, sizeof(s_status));
    memset(s_pass, 0, sizeof(s_pass));
    portEXIT_CRITICAL(&s_lock);

    world_set_net_name("none");
    return ESP_OK;
}

bool wifi_net_is_connected(void)
{
    portENTER_CRITICAL(&s_lock);
    const bool ok = s_status.connected;
    portEXIT_CRITICAL(&s_lock);
    return ok;
}

void wifi_net_get_status(wifi_net_status_t *out)
{
    if (!out) return;
    portENTER_CRITICAL(&s_lock);
    *out = s_status;
    portEXIT_CRITICAL(&s_lock);
    if (out->connected) {
        wifi_ap_record_t ap = {0};
        if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) out->rssi = ap.rssi;
    }
}

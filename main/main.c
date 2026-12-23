#include "audio.h"
#include "button.h"
#include "console.h"
#include "display.h"
#include "esp_log.h"
#include "leds.h"
#include "nvs_flash.h"
#include "spotify.h"
#include "ui.h"
#include "wifi_net.h"
#include "world.h"

static const char *TAG = "main";

static void on_button(button_event_t event)
{
    if (!display_lock()) return;
    switch (event) {
    case BUTTON_EVENT_CLICK:        ui_click(); break;
    case BUTTON_EVENT_DOUBLE_CLICK: ui_double_click(); break;
    case BUTTON_EVENT_HOLD_START:   ui_hold_start(); break;
    case BUTTON_EVENT_LONG_PRESS:   ui_long_press(); break;
    case BUTTON_EVENT_HOLD_END:     ui_hold_end(); break;
    }
    display_unlock();
}

void app_main(void)
{
    ESP_LOGI(TAG, "round-widget starting");

    esp_err_t nvs_err = nvs_flash_init();
    if (nvs_err == ESP_ERR_NVS_NO_FREE_PAGES || nvs_err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        nvs_err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(nvs_err);

    // Initialize Wi-Fi early so it gets clean contiguous SRAM before LVGL/glow buffers.
    if (wifi_net_init() != ESP_OK) ESP_LOGE(TAG, "wifi init failed");

    // First thing: switch the RGB LEDs off (their data line floats until then).
    if (leds_init() != ESP_OK) ESP_LOGE(TAG, "RGB LEDs unavailable");

    // Audio first: once the faces animate, LVGL keeps the single core busy.
    // The widget still works without sound if the codec fails to start.
    const bool audio_ok = audio_init() == ESP_OK;
    if (!audio_ok) ESP_LOGE(TAG, "audio unavailable");

    ESP_ERROR_CHECK(display_init());
    if (display_lock()) {
        ui_init();
        display_unlock();
    }
    ui_audio_cfg_t audio_cfg;
    console_load_audio_cfg(&audio_cfg);
    if (display_lock()) {
        ui_set_audio_cfg(&audio_cfg);
        display_unlock();
    }
    if (audio_ok) audio_chime();

    ESP_ERROR_CHECK(button_init(on_button));
    console_init();
    if (spotify_init() != ESP_OK) ESP_LOGE(TAG, "spotify task unavailable");
    ESP_LOGI(TAG, "ready: click = pet, double click = track or time, hold = purr, hold 2 s = sleep/wake");
}

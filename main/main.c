#include "audio.h"
#include "button.h"
#include "display.h"
#include "esp_log.h"
#include "leds.h"
#include "ui.h"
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
    if (audio_ok) audio_chime();

    ESP_ERROR_CHECK(button_init(on_button));
    world_init();
    ESP_LOGI(TAG, "ready: click = pet, double click = next face, hold = purr, hold 2 s = sleep/wake");
}

#include "audio.h"
#include "button.h"
#include "display.h"
#include "esp_log.h"
#include "ui.h"

static const char *TAG = "main";

static void on_button(button_event_t event)
{
    if (!display_lock()) return;
    if (event == BUTTON_EVENT_CLICK) {
        ui_next_face();
        display_unlock();
        audio_beep(2200, 25);
    } else {
        const bool on = ui_toggle_auto_rotate();
        display_unlock();
        audio_beep(on ? 880 : 1320, 70);
        audio_beep(on ? 1320 : 880, 70);
    }
}

void app_main(void)
{
    ESP_LOGI(TAG, "round-widget starting");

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
    ESP_LOGI(TAG, "ready: click = next face, long press = auto rotation on/off");
}

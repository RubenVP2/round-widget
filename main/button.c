#include "button.h"

#include "board.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define POLL_MS     10
#define DEBOUNCE_MS 30

static button_cb_t s_cb;

static void emit(button_event_t event)
{
    if (s_cb) s_cb(event);
}

static void button_task(void *arg)
{
    bool pressed = false;
    bool long_sent = false;
    bool hold_sent = false;
    bool last_raw = false;
    int stable_ms = 0;
    int held_ms = 0;
    int pending_clicks = 0;  // short presses waiting for the double-click window
    int since_release = 0;

    for (;;) {
        const bool raw = gpio_get_level(BOARD_BUTTON_PIN) == 0; // active low
        stable_ms = (raw == last_raw) ? stable_ms + POLL_MS : 0;
        last_raw = raw;

        if (stable_ms >= DEBOUNCE_MS && raw != pressed) {
            pressed = raw;
            if (pressed) {
                held_ms = 0;
                long_sent = false;
                hold_sent = false;
            } else if (hold_sent) {
                if (!long_sent) emit(BUTTON_EVENT_HOLD_END);
                pending_clicks = 0;
            } else {
                since_release = 0;
                if (++pending_clicks == 2) {
                    pending_clicks = 0;
                    emit(BUTTON_EVENT_DOUBLE_CLICK);
                }
            }
        }

        if (pressed) {
            held_ms += POLL_MS;
            if (!hold_sent && held_ms >= BUTTON_HOLD_MS) {
                hold_sent = true;
                pending_clicks = 0;
                emit(BUTTON_EVENT_HOLD_START);
            }
            if (!long_sent && held_ms >= BUTTON_LONG_PRESS_MS) {
                long_sent = true;
                pending_clicks = 0;
                emit(BUTTON_EVENT_LONG_PRESS);
            }
        } else if (pending_clicks == 1) {
            since_release += POLL_MS;
            if (since_release >= BUTTON_DOUBLE_CLICK_MS) {
                pending_clicks = 0;
                emit(BUTTON_EVENT_CLICK);
            }
        }
        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
    }
}

esp_err_t button_init(button_cb_t cb)
{
    s_cb = cb;
    const gpio_config_t io = {
        .pin_bit_mask = 1ULL << BOARD_BUTTON_PIN,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    esp_err_t err = gpio_config(&io);
    if (err != ESP_OK) return err;
    return xTaskCreate(button_task, "button", 2560, NULL, 5, NULL) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}

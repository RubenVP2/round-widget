// The two WS2812B LEDs share one data line (GPIO 2).
// Left alone, that line floats and the LEDs can latch any colour, so we
// always start by sending "black".
#include "leds.h"

#include "board.h"
#include "esp_check.h"
#include "led_strip.h"
#include "sdkconfig.h"

static const char *TAG = "leds";

static led_strip_handle_t s_strip;
static uint32_t s_shown = 0xffffffff;
static bool s_override;
static uint32_t s_override_rgb;
static uint32_t s_auto_rgb;

esp_err_t leds_init(void)
{
    const led_strip_config_t strip = {
        .strip_gpio_num = BOARD_RGB_LED_PIN,
        .max_leds = BOARD_RGB_LED_COUNT,
        .led_model = LED_MODEL_WS2812,
        .color_component_format = LED_STRIP_COLOR_COMPONENT_FMT_GRB,
    };
    const led_strip_rmt_config_t rmt = {
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = 10 * 1000 * 1000,
    };
    ESP_RETURN_ON_ERROR(led_strip_new_rmt_device(&strip, &rmt, &s_strip), TAG, "rmt");
    leds_set(0);
    return ESP_OK;
}

static void show(uint32_t rgb)
{
    if (!s_strip || rgb == s_shown) return;
    s_shown = rgb;
    if (rgb == 0) {
        led_strip_clear(s_strip);
        return;
    }
    for (int i = 0; i < BOARD_RGB_LED_COUNT; i++) {
        led_strip_set_pixel(s_strip, i, (rgb >> 16) & 0xff, (rgb >> 8) & 0xff, rgb & 0xff);
    }
    led_strip_refresh(s_strip);
}

void leds_set(uint32_t rgb)
{
    s_auto_rgb = rgb;
    if (s_override) return;
#if CONFIG_WIDGET_LED_MOOD
    const uint32_t k = CONFIG_WIDGET_LED_BRIGHTNESS;
    const uint32_t r = ((rgb >> 16) & 0xff) * k / 255;
    const uint32_t g = ((rgb >> 8) & 0xff) * k / 255;
    const uint32_t b = (rgb & 0xff) * k / 255;
    show((r << 16) | (g << 8) | b);
#else
    (void)rgb;
    show(0);
#endif
}

void leds_set_override(bool enabled, uint32_t rgb)
{
    s_override = enabled;
    s_override_rgb = rgb & 0xffffffu;
    if (enabled) {
        show(s_override_rgb);
    } else {
        s_shown = 0xffffffff;
        leds_set(s_auto_rgb);
    }
}

void leds_get_state(bool *override_on, uint32_t *rgb)
{
    if (override_on) *override_on = s_override;
    if (rgb) *rgb = s_override ? s_override_rgb : (s_shown == 0xffffffff ? 0 : s_shown);
}

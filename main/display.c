#include "display.h"

#include "board.h"
#include "esp_check.h"
#include "esp_lcd_gc9a01.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"

static const char *TAG = "display";

static lv_display_t *s_disp;
static lv_display_flush_cb_t s_orig_flush_cb;
static display_strip_cb_t s_capture_cb;
static void *s_capture_ctx;
static bool s_capture_aborted;

// Partial draw buffer: 16 lines, double buffered (~15.3 KB of RAM in total).
#define DRAW_BUF_LINES 16

// Extra gamma-ish registers the factory firmware sends after init.
static const uint8_t k_cmd62[] = {0x18, 0x0D, 0x71, 0xED, 0x70, 0x70, 0x18, 0x0F, 0x71, 0xEF, 0x70, 0x70};
static const uint8_t k_cmd63[] = {0x18, 0x11, 0x71, 0xF1, 0x70, 0x70, 0x18, 0x13, 0x71, 0xF3, 0x70, 0x70};

static void capture_flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map)
{
    if (s_capture_cb && !s_capture_aborted) {
        const int w = area->x2 - area->x1 + 1;
        const int h = area->y2 - area->y1 + 1;
        if (!s_capture_cb(area->x1, area->y1, w, h, (const uint16_t *)px_map, s_capture_ctx)) {
            s_capture_aborted = true;
        }
    }
    s_orig_flush_cb(disp, area, px_map);
}

esp_err_t display_init(void)
{
    const spi_bus_config_t bus = {
        .mosi_io_num = BOARD_LCD_PIN_MOSI,
        .miso_io_num = GPIO_NUM_NC,
        .sclk_io_num = BOARD_LCD_PIN_SCLK,
        .quadwp_io_num = GPIO_NUM_NC,
        .quadhd_io_num = GPIO_NUM_NC,
        .max_transfer_sz = BOARD_LCD_WIDTH * DRAW_BUF_LINES * sizeof(uint16_t),
    };
    ESP_RETURN_ON_ERROR(spi_bus_initialize(BOARD_LCD_SPI_HOST, &bus, SPI_DMA_CH_AUTO), TAG, "spi bus");

    esp_lcd_panel_io_handle_t io = NULL;
    const esp_lcd_panel_io_spi_config_t io_cfg = {
        .cs_gpio_num = BOARD_LCD_PIN_CS,
        .dc_gpio_num = BOARD_LCD_PIN_DC,
        .spi_mode = 0,
        .pclk_hz = BOARD_LCD_PCLK_HZ,
        .trans_queue_depth = 10,
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)BOARD_LCD_SPI_HOST, &io_cfg, &io),
                        TAG, "panel io");

    esp_lcd_panel_handle_t panel = NULL;
    const esp_lcd_panel_dev_config_t panel_cfg = {
        .reset_gpio_num = BOARD_LCD_PIN_RST,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_BGR,
        .bits_per_pixel = 16,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_gc9a01(io, &panel_cfg, &panel), TAG, "gc9a01");

    ESP_ERROR_CHECK(esp_lcd_panel_reset(panel));
    ESP_ERROR_CHECK(esp_lcd_panel_init(panel));
    ESP_ERROR_CHECK(esp_lcd_panel_invert_color(panel, BOARD_LCD_INVERT_COLOR));
    ESP_ERROR_CHECK(esp_lcd_panel_mirror(panel, BOARD_LCD_MIRROR_X, BOARD_LCD_MIRROR_Y));
    ESP_ERROR_CHECK(esp_lcd_panel_swap_xy(panel, BOARD_LCD_SWAP_XY));
    esp_lcd_panel_io_tx_param(io, 0x62, k_cmd62, sizeof(k_cmd62));
    esp_lcd_panel_io_tx_param(io, 0x63, k_cmd63, sizeof(k_cmd63));
    ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(panel, true));

    const lvgl_port_cfg_t port_cfg = ESP_LVGL_PORT_INIT_CONFIG();
    ESP_RETURN_ON_ERROR(lvgl_port_init(&port_cfg), TAG, "lvgl port");

    const lvgl_port_display_cfg_t disp_cfg = {
        .io_handle = io,
        .panel_handle = panel,
        .buffer_size = BOARD_LCD_WIDTH * DRAW_BUF_LINES,
        .double_buffer = true,
        .hres = BOARD_LCD_WIDTH,
        .vres = BOARD_LCD_HEIGHT,
        .monochrome = false,
        .color_format = LV_COLOR_FORMAT_RGB565,
        .rotation = {
            .swap_xy = BOARD_LCD_SWAP_XY,
            .mirror_x = BOARD_LCD_MIRROR_X,
            .mirror_y = BOARD_LCD_MIRROR_Y,
        },
        .flags = {
            .buff_dma = true,
            .swap_bytes = true,
        },
    };
    s_disp = lvgl_port_add_disp(&disp_cfg);
    if (s_disp == NULL) {
        ESP_LOGE(TAG, "lvgl display");
        return ESP_FAIL;
    }
    s_orig_flush_cb = lv_display_get_flush_cb(s_disp);

    ESP_LOGI(TAG, "GC9A01 %dx%d ready", BOARD_LCD_WIDTH, BOARD_LCD_HEIGHT);
    return ESP_OK;
}

bool display_lock(void)
{
    return lvgl_port_lock(0);
}

void display_unlock(void)
{
    lvgl_port_unlock();
}

bool display_capture(display_strip_cb_t cb, void *ctx)
{
    if (!s_disp || !s_orig_flush_cb || !cb) return false;
    lv_obj_t *scr = lv_screen_active();
    if (!scr) return false;

    s_capture_cb = cb;
    s_capture_ctx = ctx;
    s_capture_aborted = false;

    lv_display_set_flush_cb(s_disp, capture_flush_cb);
    lv_obj_invalidate(scr);
    lv_refr_now(s_disp);
    lv_display_set_flush_cb(s_disp, s_orig_flush_cb);

    s_capture_cb = NULL;
    s_capture_ctx = NULL;
    return !s_capture_aborted;
}

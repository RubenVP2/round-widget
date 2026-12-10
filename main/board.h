// Pin map of the ESP32-C3 1.28" round AI toy board.
// See docs/hardware.md for how these were found.
#pragma once

#include "driver/gpio.h"
#include "driver/spi_master.h"

// Display: GC9A01, 240x240 round, SPI
#define BOARD_LCD_SPI_HOST      SPI2_HOST
#define BOARD_LCD_PIN_SCLK      GPIO_NUM_0
#define BOARD_LCD_PIN_MOSI      GPIO_NUM_21
#define BOARD_LCD_PIN_CS        GPIO_NUM_20
#define BOARD_LCD_PIN_DC        GPIO_NUM_1
#define BOARD_LCD_PIN_RST       GPIO_NUM_NC
#define BOARD_LCD_PIN_BL        GPIO_NUM_2
#define BOARD_LCD_BL_INVERT     0
#define BOARD_LCD_PCLK_HZ       (40 * 1000 * 1000)
#define BOARD_LCD_WIDTH         240
#define BOARD_LCD_HEIGHT        240
#define BOARD_LCD_MIRROR_X      true
#define BOARD_LCD_MIRROR_Y      false
#define BOARD_LCD_SWAP_XY       false
#define BOARD_LCD_INVERT_COLOR  true

// Audio codec: ES8311 (control over I2C, data over I2S)
#define BOARD_I2C_PIN_SDA       GPIO_NUM_3
#define BOARD_I2C_PIN_SCL       GPIO_NUM_4
#define BOARD_ES8311_ADDR       0x18
#define BOARD_I2S_PIN_MCLK      GPIO_NUM_10
#define BOARD_I2S_PIN_BCLK      GPIO_NUM_8
#define BOARD_I2S_PIN_WS        GPIO_NUM_6
#define BOARD_I2S_PIN_DOUT      GPIO_NUM_5
#define BOARD_I2S_PIN_DIN       GPIO_NUM_7
#define BOARD_PA_PIN_EN         GPIO_NUM_11

// Single user button (also the BOOT strapping pin), active low
#define BOARD_BUTTON_PIN        GPIO_NUM_9

idf_component_register(
    SRCS "main.c" "display.c" "button.c" "ui.c" "audio.c" "fft.c" "pet_brain.c" "pet_face.c" "leds.c"
         "hearing.c" "glow.c" "faces.c" "world.c" "console.c"
    INCLUDE_DIRS "."
    REQUIRES esp_lcd esp_driver_gpio esp_driver_spi esp_driver_i2c esp_driver_i2s esp_timer esp_hw_support
             esp_driver_usb_serial_jtag nvs_flash
)

idf_component_register(
    SRCS "main.c" "display.c" "button.c" "ui.c" "audio.c" "fft.c" "pet_brain.c" "pet_face.c"
    INCLUDE_DIRS "."
    REQUIRES esp_lcd esp_driver_ledc esp_driver_gpio esp_driver_spi esp_driver_i2c esp_driver_i2s esp_timer esp_hw_support
)

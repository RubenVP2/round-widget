idf_component_register(
    SRCS "main.c" "display.c" "button.c" "ui.c" "audio.c" "fft.c" "pet_brain.c" "pet_face.c" "leds.c"
         "hearing.c" "glow.c" "faces.c" "face_music.c" "world.c" "console.c"
         "spotify_parse.c" "wifi_net.c" "spotify.c"
    INCLUDE_DIRS "."
    REQUIRES esp_lcd esp_driver_gpio esp_driver_spi esp_driver_i2c esp_driver_i2s esp_timer esp_hw_support
             esp_driver_usb_serial_jtag nvs_flash esp_wifi esp_netif esp_event esp_http_client mbedtls
)

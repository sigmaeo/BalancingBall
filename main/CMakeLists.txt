idf_component_register(SRCS "main.c" "game.c" "courses.c" "render.c" "stopwatch_board.c" "bmi270.c" "audio.c" "records.c"
                       INCLUDE_DIRS "."
                       PRIV_REQUIRES esp_driver_gpio esp_driver_i2c esp_driver_spi esp_driver_i2s
                                     esp_lcd esp_timer nvs_flash esp_app_format esp_driver_usb_serial_jtag
                       EMBED_FILES "../assets/splash.rgb" "../assets/meadow.rgb" "../assets/font.bin"
                                   "../assets/fanfare.pcm" "../assets/aufprall.pcm" "../assets/baeng.pcm")

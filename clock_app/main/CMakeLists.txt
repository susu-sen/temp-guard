idf_component_register(
    SRCS "main.c" "sd_music.c" "mp3_player.c"
    INCLUDE_DIRS "."
    REQUIRES
        esp_driver_gpio
        esp_driver_spi
        esp_driver_i2s
        esp_driver_sdmmc
        sdmmc
        fatfs
        vfs
        esp_lcd
        esp_timer
        nvs_flash
        esp_netif
        esp_wifi
        app_update
        esp_psram
        esp_mm
        lvgl
        esp_lvgl_port
)

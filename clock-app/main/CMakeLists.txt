idf_component_register(
    SRCS
        "main.c"
        "clock_ui.c"
        "fonts/lv_font_chinese_14_full.c"
    INCLUDE_DIRS "."
    REQUIRES
        lvgl
        esp_lvgl_port
        esp_lcd
        esp_lcd_st7796
        driver
        esp_netif
        esp_event
        esp_timer
        esp_adc
        nvs_flash
)

idf_component_register(
    SRCS "board.c" "lv_mem_psram.c"
    INCLUDE_DIRS "include"
    REQUIRES lvgl__lvgl esp_driver_i2c
    PRIV_REQUIRES
        esp_lcd
        esp_hw_support
        heap
        esp_driver_gpio
        esp_driver_ledc
        espressif__esp_lvgl_adapter
        espressif__esp_lcd_touch
        espressif__esp_lcd_touch_gt911
        waveshare__esp_lcd_ota7290b
)


# LVGL's allocator lives here (lv_mem_psram.c): keep it in the link, since only the
# LVGL library refers to it.
target_link_libraries(${COMPONENT_LIB} INTERFACE "-u lv_malloc_core")

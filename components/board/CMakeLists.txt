idf_component_register(
    SRCS "board.c"
    INCLUDE_DIRS "include"
    REQUIRES lvgl__lvgl esp_driver_i2c
    PRIV_REQUIRES
        esp_lcd
        esp_hw_support
        esp_driver_gpio
        esp_driver_ledc
        espressif__esp_lvgl_adapter
        espressif__esp_lcd_touch
        espressif__esp_lcd_touch_gt911
        waveshare__esp_lcd_ota7290b
)


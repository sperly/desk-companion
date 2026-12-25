idf_component_register(
    SRCS "ui.c" "ui_theme.c" "ui_fonts.c" "ui_widget.c" "ui_settings.c" "ui_keyboard.c" "ui_rain.c" "ui_aurora.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "."
    REQUIRES lvgl__lvgl esp_common
    PRIV_REQUIRES settings log
    EMBED_FILES "fonts/sans-light.ttf" "fonts/sans-regular.ttf" "fonts/sans-bold.ttf"
                "fonts/mono-regular.ttf" "fonts/mono-bold.ttf"
                "fonts/serif-regular.ttf" "fonts/serif-bold.ttf"
                "fonts/icons-ui.ttf" "fonts/icons-weather.ttf"
)

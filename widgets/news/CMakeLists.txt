# News widget. Its sources are compiled only when CONFIG_DESK_WIDGET_NEWS is on; switched off,
# the component is empty and nothing of the widget ends up in the firmware.
# (Requirements cannot depend on Kconfig: ESP-IDF collects them before it reads the config.)
set(srcs)
if(CONFIG_DESK_WIDGET_NEWS)
    set(srcs "news_card.c" "news.c" "news_settings.c" "news_console.c")
endif()

idf_component_register(
    SRCS ${srcs}
    PRIV_REQUIRES ui lvgl__lvgl settings net webclient console log freertos
    WHOLE_ARCHIVE
)

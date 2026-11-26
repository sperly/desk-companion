# Clock widget. Its sources are compiled only when CONFIG_DESK_WIDGET_CLOCK is on; switched off,
# the component is empty and nothing of the widget ends up in the firmware.
# (Requirements cannot depend on Kconfig: ESP-IDF collects them before it reads the config.)
set(srcs)
if(CONFIG_DESK_WIDGET_CLOCK)
    set(srcs "clock_card.c")
endif()

idf_component_register(
    SRCS ${srcs}
    PRIV_REQUIRES ui lvgl__lvgl
    WHOLE_ARCHIVE
)

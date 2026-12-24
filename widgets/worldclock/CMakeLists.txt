# World clock widget. Its sources are compiled only when CONFIG_DESK_WIDGET_WORLDCLOCK is on; switched off,
# the component is empty and nothing of the widget ends up in the firmware.
# (Requirements cannot depend on Kconfig: ESP-IDF collects them before it reads the config.)
set(srcs)
if(CONFIG_DESK_WIDGET_WORLDCLOCK)
    set(srcs "worldclock.c" "worldclock_tz.c" "worldclock_settings.c")
endif()

idf_component_register(
    SRCS ${srcs}
    PRIV_REQUIRES ui lvgl__lvgl settings net
    WHOLE_ARCHIVE
)

# Sunrise and sunset widget. Its sources are compiled only when CONFIG_DESK_WIDGET_SUN is on; switched off,
# the component is empty and nothing of the widget ends up in the firmware.
# (Requirements cannot depend on Kconfig: ESP-IDF collects them before it reads the config.)
set(srcs)
if(CONFIG_DESK_WIDGET_SUN)
    set(srcs "sun.c" "sun_calc.c")
endif()

idf_component_register(
    SRCS ${srcs}
    PRIV_REQUIRES ui lvgl__lvgl settings location
    WHOLE_ARCHIVE
)

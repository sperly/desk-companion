# Meeting widget. Its sources are compiled only when CONFIG_DESK_WIDGET_MEETING is on; switched off,
# the component is empty and nothing of the widget ends up in the firmware.
# (Requirements cannot depend on Kconfig: ESP-IDF collects them before it reads the config.)
#
# device/meeting_ble.c is the firmware's link to the PC; the simulator builds meeting_ble_sim.c
# instead (it builds every .c file of the folder except those in subfolders).
set(srcs)
if(CONFIG_DESK_WIDGET_MEETING)
    set(srcs "meeting_card.c" "meeting.c" "meeting_settings.c" "meeting_console.c" "device/meeting_ble.c")
endif()

idf_component_register(
    SRCS ${srcs}
    PRIV_REQUIRES ui lvgl__lvgl settings console log freertos bt espressif__esp_hosted espressif__cjson net
    WHOLE_ARCHIVE
)

# Mail widget. Its sources are compiled only when CONFIG_DESK_WIDGET_MAIL is on; switched off,
# the component is empty and nothing of the widget ends up in the firmware.
# (Requirements cannot depend on Kconfig: ESP-IDF collects them before it reads the config.)
set(srcs)
if(CONFIG_DESK_WIDGET_MAIL)
    set(srcs "mail_card.c" "mail.c" "mail_settings.c" "mail_console.c")
endif()

idf_component_register(
    SRCS ${srcs}
    PRIV_REQUIRES ui lvgl__lvgl settings net webclient audio console log freertos esp-tls mbedtls
    WHOLE_ARCHIVE
)

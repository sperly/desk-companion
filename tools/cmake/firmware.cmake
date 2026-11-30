# Firmware targets of the host build. Each one runs idf.py (through idf.cmake) on its own
# ESP-IDF build tree, DESK_FIRMWARE_DIR, either with the ESP-IDF set up in the shell
# (DESK_IDF=host) or in the espressif/idf container, with nothing to install but Docker
# (DESK_IDF=docker). The default is host when IDF_PATH is set at configure time.
#
#   firmware        idf.py build (part of the default target)
#   flash           build and flash
#   monitor         serial monitor (Ctrl+] quits)
#   flash-monitor   build, flash, then monitor
#   menuconfig      edit sdkconfig
#   size            firmware size summary
#   erase-flash     erase the whole flash, settings included
#   idf-shell       bash with ESP-IDF and the board's port (docker only; erase-flash, esptool, ...)
#
# The board is on DESK_PORT, /dev/ttyACM0 unless ESPPORT was set when configuring.
#
# In the container, the project is mounted at the same path as on the host, so paths in errors
# and compile_commands.json are valid outside it. ccache and the component manager cache live in
# .cache/idf-home (gitignored), so later builds are fast. The image's ESP-IDF version matches
# dependencies.lock; change both together.

if(DEFINED ENV{IDF_PATH})
    set(default_idf host)
else()
    set(default_idf docker)
endif()
set(DESK_IDF ${default_idf} CACHE STRING "Where idf.py runs: host (ESP-IDF set up in the shell) or docker")
set_property(CACHE DESK_IDF PROPERTY STRINGS host docker)
set(DESK_IDF_IMAGE "espressif/idf:v6.1.1" CACHE STRING "ESP-IDF container image for DESK_IDF=docker")

if(DEFINED ENV{ESPPORT})
    set(default_port "$ENV{ESPPORT}")
else()
    set(default_port /dev/ttyACM0)
endif()
set(DESK_PORT "${default_port}" CACHE STRING "Serial port of the board")
set(DESK_FIRMWARE_DIR "${CMAKE_BINARY_DIR}/firmware" CACHE PATH "ESP-IDF build tree of the firmware")

set(firmware_in_all ALL)
if(DESK_IDF STREQUAL "docker")
    find_program(DESK_DOCKER NAMES docker podman)
    if(NOT DESK_DOCKER)
        message(WARNING "Firmware: no ESP-IDF in this shell (IDF_PATH) and no docker; the firmware "
            "targets will fail. Install Docker, or set up ESP-IDF and configure with -DDESK_IDF=host.")
        set(firmware_in_all "")
    endif()
elseif(NOT DESK_IDF STREQUAL "host")
    message(FATAL_ERROR "DESK_IDF must be host or docker, not '${DESK_IDF}'")
endif()
message(STATUS "Firmware: idf.py runs on ${DESK_IDF}, build tree ${DESK_FIRMWARE_DIR}")

# desk_idf_target(<name> <comment> [ALL] [SERIAL|SERIAL_OPTIONAL] [INTERACTIVE] [SHELL] <idf.py args>...)
function(desk_idf_target name comment)
    cmake_parse_arguments(PARSE_ARGV 2 arg "ALL;SERIAL;SERIAL_OPTIONAL;INTERACTIVE;SHELL" "" "")
    set(serial "")
    if(arg_SERIAL)
        set(serial required)
    elseif(arg_SERIAL_OPTIONAL)
        set(serial optional)
    endif()
    set(all "")
    if(arg_ALL)
        set(all ${firmware_in_all})
    endif()
    add_custom_target(${name} ${all}
        COMMAND "${CMAKE_COMMAND}"
            "-DMODE=${DESK_IDF}"
            "-DSOURCE_DIR=${CMAKE_SOURCE_DIR}"
            "-DBUILD_DIR=${DESK_FIRMWARE_DIR}"
            "-DPORT=${DESK_PORT}"
            "-DSERIAL=${serial}"
            "-DINTERACTIVE=${arg_INTERACTIVE}"
            "-DSHELL=${arg_SHELL}"
            "-DDOCKER=${DESK_DOCKER}"
            "-DIMAGE=${DESK_IDF_IMAGE}"
            -P "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/idf.cmake" -- ${arg_UNPARSED_ARGUMENTS}
        COMMENT "${comment}"
        USES_TERMINAL
        VERBATIM
    )
endfunction()

desk_idf_target(firmware "Building the firmware" ALL build)
desk_idf_target(flash "Building and flashing the firmware" SERIAL flash)
desk_idf_target(monitor "Serial monitor (Ctrl+] quits)" SERIAL INTERACTIVE monitor)
desk_idf_target(flash-monitor "Building, flashing and monitoring the firmware" SERIAL INTERACTIVE flash monitor)
desk_idf_target(menuconfig "Firmware configuration" INTERACTIVE menuconfig)
desk_idf_target(size "Firmware size" size)
desk_idf_target(erase-flash "Erasing the flash" SERIAL erase-flash)
if(DESK_IDF STREQUAL "docker")
    desk_idf_target(idf-shell "Shell with ESP-IDF (firmware tree: ${DESK_FIRMWARE_DIR})"
        SERIAL_OPTIONAL INTERACTIVE SHELL)
endif()

# Runs idf.py for a firmware target of the host build (see firmware.cmake):
#
#   cmake -DMODE=host|docker -DSOURCE_DIR=<project> -DBUILD_DIR=<firmware tree> [-DPORT=<port>]
#         [-DSERIAL=required|optional] [-DINTERACTIVE=ON] [-DSHELL=ON] [-DDOCKER=<docker>]
#         [-DIMAGE=<image>] -P idf.cmake -- <idf.py arguments>
#
# SHELL starts bash instead of idf.py (docker only). The port is checked here, at build time,
# because the board is often plugged in after configuring.

set(idf_args "")
set(after_separator OFF)
math(EXPR last_arg "${CMAKE_ARGC} - 1")
foreach(i RANGE ${last_arg})
    if(after_separator)
        list(APPEND idf_args "${CMAKE_ARGV${i}}")
    elseif("${CMAKE_ARGV${i}}" STREQUAL "--")
        set(after_separator ON)
    endif()
endforeach()

set(use_port OFF)
if(SERIAL)
    if(EXISTS "${PORT}")
        set(use_port ON)
    elseif(SERIAL STREQUAL "required")
        message(FATAL_ERROR "No board at ${PORT}. Plug it in, or configure the port: "
            "cmake -DDESK_PORT=<port> <build dir>")
    endif()
endif()
if(use_port AND NOT SHELL)
    list(PREPEND idf_args -p "${PORT}")
endif()
list(PREPEND idf_args -C "${SOURCE_DIR}" -B "${BUILD_DIR}")

if(MODE STREQUAL "host")
    if(NOT DEFINED ENV{IDF_PATH})
        message(FATAL_ERROR "ESP-IDF is not set up in this shell. Run '. <esp-idf>/export.sh' "
            "first, or use the container: cmake -DDESK_IDF=docker <build dir>")
    endif()
    find_program(idf_py NAMES idf.py HINTS "$ENV{IDF_PATH}/tools" NO_CACHE REQUIRED)
    set(command "${idf_py}" ${idf_args})
elseif(MODE STREQUAL "docker")
    if(NOT DOCKER)
        message(FATAL_ERROR "docker not found. Install Docker, or set up ESP-IDF and use it: "
            "cmake -DDESK_IDF=host <build dir>")
    endif()

    # Docker would create missing mount points owned by root.
    set(idf_home "${SOURCE_DIR}/.cache/idf-home")
    file(MAKE_DIRECTORY "${BUILD_DIR}" "${idf_home}")

    execute_process(COMMAND id -u OUTPUT_VARIABLE uid OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
    execute_process(COMMAND id -g OUTPUT_VARIABLE gid OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
    set(command "${DOCKER}" run --rm --init --user "${uid}:${gid}"
        --volume "${SOURCE_DIR}:${SOURCE_DIR}" --workdir "${SOURCE_DIR}"
        --env "HOME=${idf_home}" --env IDF_CCACHE_ENABLE=1)
    cmake_path(IS_PREFIX SOURCE_DIR "${BUILD_DIR}" NORMALIZE build_in_source)
    if(NOT build_in_source)
        list(APPEND command --volume "${BUILD_DIR}:${BUILD_DIR}")
    endif()
    if(use_port)
        # The device keeps its host group (dialout, uucp, ...), so add that group by number.
        execute_process(COMMAND stat -c %g "${PORT}" OUTPUT_VARIABLE port_gid
            OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
        list(APPEND command --device "${PORT}:${PORT}" --group-add "${port_gid}" --env "ESPPORT=${PORT}")
    endif()
    if(INTERACTIVE)
        list(APPEND command --interactive --tty)
    endif()
    list(APPEND command --entrypoint /opt/esp/entrypoint.sh "${IMAGE}")
    if(SHELL)
        message(STATUS "Firmware tree: ${BUILD_DIR}, e.g. idf.py -B ${BUILD_DIR} erase-flash")
        list(APPEND command bash)
    else()
        list(APPEND command idf.py ${idf_args})
    endif()
else()
    message(FATAL_ERROR "MODE must be host or docker, not '${MODE}'")
endif()

execute_process(COMMAND ${command} WORKING_DIRECTORY "${SOURCE_DIR}" RESULT_VARIABLE result)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "idf.py failed (${result})")
endif()

cmake_minimum_required(VERSION 3.22)

# One project for everything. When idf.py configures it (idf.py sets ESP_PLATFORM), this is the
# ESP-IDF firmware. With plain cmake it is the host build: targets that run idf.py for the
# firmware (on this machine or in the ESP-IDF container), the PC simulator, and the
# simulator's SD card image. See "Build" in README.md.
#
#   cmake -B build                          configure (once)
#   cmake --build build                     firmware and simulator
#   cmake --build build --target <target>   firmware, flash, monitor, simulator, run, shots, ...

if(ESP_PLATFORM)
    if(DESK_HOST_BUILD)
        message(FATAL_ERROR "${CMAKE_BINARY_DIR} is the host build (cmake -B ...), not an ESP-IDF "
            "build tree. Build the firmware with 'cmake --build <dir> --target firmware', or give "
            "idf.py the firmware tree: 'idf.py -B <dir>/firmware ...'. Then configure the host "
            "build again with 'cmake -B <dir>'.")
    endif()

    # Dashboard widgets: every folder in widgets/ is a component that holds one whole widget
    # (card, service, settings, console commands). See widgets/README.md.
    set(EXTRA_COMPONENT_DIRS widgets)

    include($ENV{IDF_PATH}/tools/cmake/project.cmake)
    project(desk_companion)
    return()
endif()

project(desk_companion_host LANGUAGES NONE)
set(DESK_HOST_BUILD ON CACHE INTERNAL "This tree is the host build, not an ESP-IDF one")
set(CMAKE_EXPORT_COMPILE_COMMANDS ON CACHE BOOL "Write compile_commands.json (simulator sources)")

include(tools/cmake/firmware.cmake)

# A persistent, writable card for simulator testing. It is not a build output, so neither
# 'clean' nor a firmware rebuild erases files added to the card.
set(DESK_SD_IMAGE "${CMAKE_BINARY_DIR}/sd.img" CACHE FILEPATH "Simulator SD card image")
set(DESK_SD_SIZE_MB 128 CACHE STRING "Size of a new simulator SD card image in MiB")
add_custom_target(sdimage
    COMMAND "${CMAKE_COMMAND}"
        "-DSD_IMAGE=${DESK_SD_IMAGE}"
        "-DSD_SIZE_MB=${DESK_SD_SIZE_MB}"
        -P "${CMAKE_SOURCE_DIR}/tools/cmake/sd_image.cmake"
    COMMENT "Preparing writable simulator SD card image"
    VERBATIM
)

option(DESK_SIMULATOR "Build the PC simulator" ON)
if(DESK_SIMULATOR)
    include(CheckLanguage)
    check_language(C)
    if(CMAKE_C_COMPILER)
        enable_language(C)
        add_subdirectory(tools/simulator)
    else()
        message(WARNING "Simulator: left out, no C compiler found")
    endif()
endif()

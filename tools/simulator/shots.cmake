# Screenshots of every theme (target shots): pages, settings, each widget's sheet, the widgets
# sheet and a drag. THEME=<name> in the environment renders one theme only.
#
#   cmake -DSIMULATOR=<simulator> -DSHOTS_DIR=<dir> -P shots.cmake

file(GLOB old_shots "${SHOTS_DIR}/*.png")
if(old_shots)
    file(REMOVE ${old_shots})
endif()

set(command "${SIMULATOR}" --shots "${SHOTS_DIR}")
if(NOT "$ENV{THEME}" STREQUAL "")
    list(APPEND command "$ENV{THEME}")
endif()
execute_process(COMMAND ${command} RESULT_VARIABLE result)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "Simulator screenshots failed (${result})")
endif()

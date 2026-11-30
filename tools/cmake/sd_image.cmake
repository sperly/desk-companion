# Run only on request; dosfstools is not needed for normal firmware builds.
if(EXISTS "${SD_IMAGE}")
    message(STATUS "Keeping existing SD image: ${SD_IMAGE}")
    return()
endif()

if(NOT SD_SIZE_MB MATCHES "^[0-9]+$" OR SD_SIZE_MB LESS 64)
    message(FATAL_ERROR "SD_SIZE_MB must be an integer of at least 64 MiB for FAT32")
endif()
find_program(MKFS_FAT NAMES mkfs.fat mkfs.vfat REQUIRED)
get_filename_component(image_dir "${SD_IMAGE}" DIRECTORY)
file(MAKE_DIRECTORY "${image_dir}")
math(EXPR size_kib "${SD_SIZE_MB} * 1024")

# Format a temporary file so a failed mkfs cannot leave an unusable sd.img.
set(temp_image "${SD_IMAGE}.tmp")
file(REMOVE "${temp_image}")
execute_process(
    COMMAND "${MKFS_FAT}" -C -F 32 -n DESKSD "${temp_image}" "${size_kib}"
    RESULT_VARIABLE result
)
if(NOT result STREQUAL "0")
    file(REMOVE "${temp_image}")
    message(FATAL_ERROR "Could not create FAT32 SD image (mkfs.fat: ${result})")
endif()
file(CHMOD "${temp_image}" PERMISSIONS OWNER_READ OWNER_WRITE GROUP_READ WORLD_READ)
file(RENAME "${temp_image}" "${SD_IMAGE}")
message(STATUS "Created writable ${SD_SIZE_MB} MiB SD image: ${SD_IMAGE}")

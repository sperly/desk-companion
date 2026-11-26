#pragma once

/** Use this FAT disk image as the uSD card (NULL or "" = empty slot). Call before sdcard_mount(). */
void sim_sdcard_set_image(const char *path);

/** The image set with sim_sdcard_set_image(), NULL if none. */
const char *sim_sdcard_image(void);

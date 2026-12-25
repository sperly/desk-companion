#pragma once

/*
 * Background images for the themes: JPEG, PNG, BMP and GIF files in BACKGROUNDS_DIR on the uSD card,
 * listed for the settings and decoded to fill the screen. Which theme uses which file
 * is the UI's setting ui.backgrounds; this only reads files. Shared with the simulator.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "sdcard.h"

#define BACKGROUNDS_DIR SDCARD_MOUNT_POINT "/backgrounds"

/** File names (not paths) of the images in BACKGROUNDS_DIR, sorted. Returns how many. */
int backgrounds_list(char (*names)[64], int max);

/**
 * Decode BACKGROUNDS_DIR/name to w x h RGB565 pixels in px: scaled to cover the area and
 * centred, cropping what sticks out. On failure a short reason goes to err.
 */
bool backgrounds_load(const char *name, uint16_t *px, int w, int h, char *err, size_t err_size);

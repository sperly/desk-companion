#pragma once

#include "esp_err.h"

/** Start the interactive serial console (USB Serial/JTAG) with the DeskCompanion commands. */
esp_err_t desk_console_start(void);

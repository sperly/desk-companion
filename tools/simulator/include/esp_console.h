#pragma once
/* The part of esp_console that widgets use to register their commands. The simulator
 * has no console, so registering does nothing (see esp_sim.c). */
#include "esp_err.h"

typedef int (*esp_console_cmd_func_t)(int argc, char **argv);

typedef struct {
    const char *command;
    const char *help;
    const char *hint;
    esp_console_cmd_func_t func;
    void *argtable;
} esp_console_cmd_t;

esp_err_t esp_console_cmd_register(const esp_console_cmd_t *cmd);

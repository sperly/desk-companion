#pragma once

/*
 * uibench: how long the dashboard takes to draw on this chip, with no panel connected.
 * Blocks the console until the run finishes. Runs once per boot.
 */

/** Returns 0 on success, 1 if the run was refused (display present or already run). */
int ui_bench_run(void);

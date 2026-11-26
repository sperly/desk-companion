#pragma once

/**
 * Create the user interface and keep it in sync with the data modules
 * (weather, news, mail), the network state and the ui.theme setting.
 * Does nothing when there is no display.
 */
void ui_bridge_start(void);

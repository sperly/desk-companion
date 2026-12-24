# Local copy of espressif/esp_lvgl_adapter 0.8.0

This is the registry component `espressif/esp_lvgl_adapter` 0.8.0
(esp-iot-solution commit 4a569c9a), with `benchmark/`, `test_apps/`, `CHECKSUMS.json` and the
bundled IDF patch left out. `components/board/idf_component.yml` points the dependency here
with `override_path`, so the component manager no longer downloads it.

## Changes

All changes but the last are behind `CONFIG_ESP_LVGL_ADAPTER_PARTIAL_ROTATE_ASYNC` (off by default; on in
the project's `sdkconfig.defaults`). With the option off the code behaves like 0.8.0.

- `Kconfig`: the option.
- `src/display/display_manager.c`, `display_manager_setup_tear_buffers()`: in the
  DOUBLE/TRIPLE_PARTIAL modes the draw buffer honours `profile.use_psram`, which 0.8.0
  ignores (it always takes internal RAM, which fails for a 160-row buffer of a 1920-px-wide
  screen). With rotation, a second draw buffer of the same size is allocated; if it does not
  fit, the adapter falls back to rotating synchronously.
- `src/display/bridge/v9/lvgl_bridge_v9.c`, the partial rotate flush: when LVGL has two draw
  buffers, every strip but a frame's last is rotated with a non-blocking PPA operation on a
  PPA client of its own, and the flush returns at once. The PPA's done interrupt marks the
  flush ready, and LVGL carries on drawing the next strip into the other buffer meanwhile.
  LVGL waits for a flush to finish before the next one, so only one rotation is ever in
  flight, and the frame's last strip (rotated synchronously, as before) finds all earlier
  strips in the frame buffer before the frame is handed to the panel. LVGL's flush wait
  sleeps on a semaphore instead of spinning.

- `esp_lv_adapter_get_shown_buf()` (always present, not behind the option): the frame buffer
  last handed to the panel, through a new optional bridge entry `get_shown_buf` (v9 bridge
  only). The project's page slide (`components/board/board_slide.c`) copies the page on
  screen from it instead of drawing it again.

Measured with `uibench` (headless, 360 MHz, full repaint of every page): 71.6 ms with one
160-row buffer, 59.7 ms with two.

## Updating

The unmodified 0.8.0 copy and the local changes are separate commits, so
`git log -- vendor/esp_lvgl_adapter` finds the first and `git diff <it> -- vendor/esp_lvgl_adapter`
shows the changes. Copy the new release over this folder (leaving out the same files), re-apply
the changes, and keep the version range in `components/board/idf_component.yml` in step.

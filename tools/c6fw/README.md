# ESP32-C6 co-processor firmware

The C6 next to the P4 runs ESP-Hosted's co-processor firmware: Wi-Fi and Bluetooth LE for the
P4 over SDIO. This is ESP-Hosted's `bluetooth/esp_hosted_nimble/bleprph_wifi_coex/cp` example,
built against the same ESP-Hosted as the P4 (`managed_components/espressif__esp_hosted`, so
build the P4 firmware once first). The C6 has to match the P4's ESP-Hosted major version.

Build (ESP-IDF 6.1.1 in Docker, from the repository root):

```bash
docker run --rm -v "$PWD":/repo -w /repo/tools/c6fw espressif/idf:v6.1.1 bash -c '. $IDF_PATH/export.sh >/dev/null && idf.py set-target esp32c6 && idf.py build'
```

The image is `tools/c6fw/build/eh_cp_bt_wifi_hosted_hci_mcu.bin` (the app, not a merged
image). Put it somewhere the device can reach and update the C6 from the device console:

```
c6ota http://<pc>:<port>/eh_cp_bt_wifi_hosted_hci_mcu.bin
c6ota /sdcard/eh_cp_bt_wifi_hosted_hci_mcu.bin
```

For example `python3 -m http.server 8086` in `tools/c6fw/build` on a PC on the same network.
The device checks the image is a C6 app, reads it into PSRAM, stops Wi-Fi and sends it; the C6
writes it to its spare app slot and switches only when it is complete, and both chips then
restart. Wi-Fi and Bluetooth are down for about 20 s. See requirement N-3.

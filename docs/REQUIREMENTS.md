# DeskCompanion - Requirements

Always-on desk companion: a wide landscape dashboard showing mail, music, weather, news and a flip clock,
running on an ESP32-P4 board with a DSI touch display.

Status legend: **Decided** = confirmed by the owner, **Verified** = checked on hardware or in vendor sources,
**Assumed** = taken from reference code/docs, not yet confirmed on this board, **Open** = needs a decision.

---

## 1. Goals and scope

| ID | Requirement |
|----|-------------|
| G-1 | Show glanceable widgets on one device: Gmail unread, Spotify now playing (with controls), weather, news headlines, flip clock/date. Further widgets may follow. |
| G-2 | Prototype first, polish later. Single-user, personal use. |
| G-3 | Every user-visible behaviour is configurable from an on-device settings screen ("everything"). |
| G-4 | The device is always powered and never sleeps. |
| G-5 | The UI language is English. |
| G-6 | The data and communication parts must run **without the display attached** (headless), so they can be developed and tested independently. |

Out of scope for now: microphone/voice input, music playback, a companion backend server, Ethernet, evening
dimming to a lower level (see D-2).

---

## 2. Hardware

### 2.1 Board - Guition JC-ESP32P4-M3-DEV (Verified / Assumed)

- ESP32-P4, dual core RISC-V, **chip revision v1.3** (Verified with `esptool chip-id`), 32 MB PSRAM (Verified, boot log), 16 MB flash (Verified).
- ESP32-C6 co-processor for Wi-Fi 6 and BLE 5 (vendor spec). Wi-Fi for data, BLE for the Meeting widget; no wired network.
- SD card slot (SDIO 3.0), available for graphics and caches (Decided).
- 5 V supply, always on (Decided).
- Audio: ES8311 codec expected. An I2C device answers at 0x18 on the shared bus (Verified), which matches the ES8311 default address.

### 2.2 Display - Waveshare 8.8-DSI-TOUCH-A

- 8.8" IPS, native **480 x 1920 portrait**, 2-lane MIPI-DSI, 10-point capacitive touch (vendor).
- Display IC **OTA7290B**, touch IC **GT9271** (GT911 protocol) (vendor wiki).
- Mounted **sideways**: the UI is a **1920 x 480 landscape** surface, rotated in software (default 90 degrees, 270 selectable) (Decided).
- Display attached: **yes**, with its separate 5 V lead (Waveshare: at least 0.43 A). The firmware still copes without it (see G-6, R-HDL).
- Bring-up: the panel must **not** get a DCS software reset: after one it stayed dark with the backlight on and no longer answered the ID read (Verified). `board.c` follows Waveshare's sequence without it: 0x45 register 0x95 = 0x11, 0x17, wait 1 s, then MADCTL 0x00, SLPOUT, 120 ms, DISPON, then the DPI stream.

### 2.3 Pin map

| Function | Pins | Source |
|----------|------|--------|
| I2C (touch, codec, backlight) | SDA GPIO7, SCL GPIO8 | Decided / Verified (scan finds 0x18) |
| Touch | I2C only (GT9271 at 0x5D). The Waveshare ribbon has no touch INT or RST line, so it is polled; GPIO21/22 are for Guition's own panels | Verified |
| Backlight | PWM GPIO23; alternative Waveshare I2C controller 0x45, register 0x96 | Decided / Assumed |
| Display | DSI data 0/1 and clock lanes | Decided |
| Audio (ES8311) | I2S MCLK 13, SCLK 12, LRCK 10, DOUT 9, DIN 48, power-amp enable 11 | Assumed (Espressif EV-board BSP used by Guition demos) |
| C6 link (ESP-Hosted, SDIO slot 1) | CMD 19, CLK 18, D0-D3 14-17, C6 reset 54 | Assumed (demo defaults) |
| SD card (SDMMC slot 0) | D0-D3 39-42, CMD 44, CLK 43 | Pins verified on the Guition schematic (SD_DATA0-3, SD_CLK, SD_CMD). IO power from on-chip LDO 4: from the Waveshare P4-Nano BSP, not yet verified on this board |

All "Assumed" pins must be checked against the Guition schematic (the PDF in the vendor repo is image-only).

---

## 3. Software platform

| ID | Requirement | Status |
|----|-------------|--------|
| S-1 | Language C (C/C++ capable), framework ESP-IDF **v6.1.1** (`/home/erli/.espressif/v6.1.1/esp-idf`, Python env `idf6.1_py3.14_env`). | Decided |
| S-2 | UI with LVGL 9.6 through `espressif/esp_lvgl_adapter` 0.8.0, partial rendering with triple buffering and software rotation. | Decided |
| S-3 | Panel brought up in `components/board/board.c` with the commands and timings of `waveshare/esp_lcd_ota7290b` 2.0.0 (that driver itself sends a software reset, see 2.2); touch via `esp_lcd_touch_gt911`. | Verified |
| S-4 | Build for ESP32-P4 revisions **below v3.0** (`CONFIG_ESP32P4_SELECTS_REV_LESS_V3=y`); the chip is v1.3. | Verified |
| S-5 | Flash layout (16 MB): NVS 64 KB, otadata, phy_init, two OTA app slots of 4 MB, ~8 MB `storage` (LittleFS) for assets, caches and C6 firmware images. | Decided |
| S-6 | PSRAM at 200 MHz, XIP from PSRAM, CPU 360 MHz. | Verified |
| S-7 | Settings persisted in NVS; secrets (tokens, passwords) never logged. Flash encryption is optional later. | Decided |
| S-8 | uSD card on SDMMC slot 0, 4-bit, mounted as FAT at `/sdcard`. Album art cache in `/sdcard/art`, capped at 64 MB (oldest files removed). A missing card is not an error. Console: `sd` (status), `sd mount`, `sd unmount`, `sd test`. | Implemented; card not yet tested on hardware |

---

## 4. Functional requirements - widgets

### 4.1 Flip clock and date (W-CLK)

- W-CLK-1: Split-flap / card-flip animation for the digits. (Decided)
- W-CLK-2: Date shown with the clock.
- W-CLK-3: 12/24 h, seconds on/off, date format and timezone are settings. Default timezone Europe/Stockholm. (Decided)
- W-CLK-4: Time from SNTP after Wi-Fi is up.

### 4.2 Gmail unread (W-MAIL)

- W-MAIL-1: Personal Gmail account, unread messages in the **Inbox** only. (Decided)
- W-MAIL-2: List of the latest N unread messages, showing sender and subject. **N default 5, configurable.** (Decided)
- W-MAIL-3: Refresh interval configurable, **1-59 minutes**. (Decided)
- W-MAIL-4: Read-only; opening or replying to mail is out of scope.
- W-MAIL-5: **Authentication: IMAP over TLS (`imap.gmail.com:993`) with a Google app password.** (Decided; replaces the OAuth idea. Google's device-code flow does not allow Gmail scopes, and OAuth refresh tokens of apps in "Testing" status expire after about 7 days.) Requires 2-step verification on the Google account; the app password never expires until revoked. Entered on the device (settings `mail.user`, `mail.pass`; spaces in the password are ignored).
- W-MAIL-6: Backend built. The inbox is opened read-only (EXAMINE) and only headers are fetched, so nothing is marked as read and no message bodies are downloaded. Sender and subject are decoded (RFC 2047, UTF-8 and ISO-8859-1), so Swedish characters work. A rejected login is not retried automatically (avoids account lockout); the state `authentication failed` is shown until a mail setting changes. Console: `mail`, `mail refresh`. Settings: `mail.user`, `mail.pass`, `mail.count` (1-10), `mail.refresh_min` (1-59). Parsing verified offline with Gmail-style responses; the TLS connection and login rejection verified on the device. **Still to verify with a real account.**
- W-MAIL-7: A new unread message triggers the **mail notification sound** (see 4.6).

### 4.3 Spotify (W-SPOT)

- W-SPOT-1: Now playing: track, artist, album art. Album art is cached on the SD card. (Decided)
- W-SPOT-2: Controls: play/pause, next, previous. Volume, seek, shuffle and repeat are **not** wanted. (Decided)
- W-SPOT-3: Play queue shown **read-only**. (Decided)
- W-SPOT-4: Poll interval configurable, **1-599 seconds**. (Decided)
- W-SPOT-5: Owner has Spotify Premium and will register a developer app. Current Spotify developer rules must be checked before relying on the API.
- W-SPOT-6: Spotify has no device-code flow: the refresh token is generated once on a PC (Authorization Code with PKCE) and entered on the device. (Decided approach)

**Implementation (`components/spotify`, `tools/spotify_login.py`):**

- Native ESP-IDF module. It refreshes access tokens with the refresh token grant and saves a rotated refresh token. No client secret is stored on the device.
- Reads `me/player` (now playing) every poll. The queue (`me/player/queue`, read-only) is read when the track changes or every 30 s, because it lists every track with its metadata. Its response limit is 512 KB; player and control responses use 64 KB. Play/pause uses `me/player/play` or `me/player/pause`, next and previous use `me/player/next` and `me/player/previous`.
- Cover art: the image closest to 300 px is decoded to RGB565 in PSRAM and cached on the SD card in `/sdcard/art`, keyed by URL. The UI scales it to 280 px.
- Settings: `spotify.client_id`, `spotify.refresh_token` (secret, masked), `spotify.poll_s` (1-599, default 5).
- Console: `spotify` (status), `spotify refresh`, `spotify playpause`, `spotify next`, `spotify prev`.
- Login for the PC: `python3 tools/spotify_login.py <client_id>` prints the device console commands. With `--sim` it writes the same two settings to `tools/simulator/sim_nvs.txt`, and the simulator then runs the real module.
- Simulator: compiles the real module. JPEG decoding uses libjpeg (`tools/simulator/src/jpeg_sim.c`, same API as `esp_new_jpeg`), and there is no SD card, so the art cache is off.
- Status: built and flashed. Verified on hardware: unconfigured state, and a fake login gives the "login expired" message from a real token request. Not yet verified with a real account (needs the developer app and the login helper).
- Spotify Developer Terms: the Web API is used for personal playback control. Album art is shown with the track it belongs to. Spotify attribution (logo or link) is not on the device screen yet and must be added before any wider release.
- Development Mode (since the 2026 changes): Premium is required, one Client ID, at most five users per app, and some endpoints are restricted. Player endpoints are still available.

### 4.4 Weather (W-WX)

- W-WX-1: Current conditions plus a **3-day forecast**. (Decided)
- W-WX-2: Provider Open-Meteo (no API key). Location(s), units and refresh interval are settings. (Decided)
- W-WX-4: **Location (built).** The place is a shared service, `components/location`, used by weather, sun and moon: settings `location.name`, `location.country` (search filter, default `SE`, empty = worldwide) and `location.coords` (hidden). The old keys `weather.location`, `weather.country` and `weather.coords` still work as aliases and use the same NVS entries, so a stored place carried over. Search is a type-ahead on the Open-Meteo geocoding API (`location_search`, 2+ characters, up to 10 candidates); a pick stores the exact position with a label. A name set by hand is looked up once the network is ready and the position is stored. Console: `location`, `location search <text>`, `location pick <n>`; touch: Settings > Location. Search ignores accents (`Malmo` finds Malmö); local spellings that differ more, such as `Goteborg` for Göteborg, are not matched, but the English name `Gothenburg` is.
- W-WX-3: Backend built and verified on hardware (headless). The location is a city name resolved with the Open-Meteo geocoding API (cached until the name changes). The data holds current temperature, feels-like, wind, weather code and day/night, plus 4 daily entries (today + 3) with min/max, weather code and rain probability. Settings: `weather.units` (metric: degC and m/s, imperial: degF and mph), `weather.refresh_min` (5-240). Changing a setting refetches immediately; failures retry with backoff (30 s up to 10 min).

### 4.5 News (W-NEWS)

- W-NEWS-1: RSS/Atom feeds, configurable list, **headlines only**. (Decided)
- W-NEWS-2: Number of feeds, headlines per feed and refresh interval are settings.
- W-NEWS-3: Pre-set default feed (Sweden, Swedish): `https://news.google.com/rss?hl=sv&gl=SE&ceid=SE:sv`. (Decided)
- W-NEWS-4: Backend built and verified on hardware (headless) with Google News SE, BBC and SVT feeds. RSS 2.0 and Atom; titles, publisher (`<source>`) and publication date. Up to 8 feeds in `news.feeds` (space-separated), `news.count` headlines per feed (1-20), merged newest first, duplicates removed, 30 kept. One unreachable feed does not affect the others. Setting `news.refresh_min` (1-240).

### 4.6 Mail notification sound (W-SND)

- W-SND-1: Audio output through the on-board ES8311 codec (I2S + I2C control, power-amp enable pin). The code must fail gracefully when no codec or speaker is present. (Decided)
- W-SND-2: A sound is played when new unread mail arrives. (Decided)
- W-SND-3: **Sound selection and volume are configurable in settings.** (Decided)
- W-SND-4: Sounds are generated or embedded in firmware (no files required); a "test sound" action exists in settings and on the serial console.
- W-SND-5: Notification sound may be disabled and respects a volume of 0.
- W-SND-6: Works headless; no display needed to hear it.

### 4.7 Optional widgets (W-OPT)

Built in by default (each has its `CONFIG_DESK_WIDGET_*` switch), but not on the dashboard until switched on in Settings > Dashboard. Built, not yet tried on the display.

- W-OPT-1 World clock (`worldclock`): the time in three cities picked from a built-in list of 51 (`worldclock.city1..3`, wheels on its settings sheet), with day/night, Today/Tomorrow/Yesterday and the difference to local time. Each city's POSIX zone rule is evaluated by the widget itself, so the device's own `TZ` is never switched; checked against glibc for every city every 30 min over 2025-2027.
- W-OPT-2 Analogue clock (`analog`): dial styles classic, roman, station (railway), minimal and dots (`analog.style`), second hand and date window on/off (`analog.seconds`, `analog.date`). Theme colours.
- W-OPT-3 Calendar (`calendar`): this month or this week (`calendar.view`), Monday or Sunday first (`calendar.week_start`), ISO week numbers on/off (`calendar.week_numbers`), today marked.
- W-OPT-4 Stopwatch (`stopwatch`): start/stop/resume, lap and reset on the card, hundredths, the latest three laps with split and total. Not kept over a restart.
- W-OPT-5 Sunrise and sunset (`sun`): for the location; sunrise, sunset, day length and its change since yesterday, a band of the day's light with a marker for now, and the golden (-4 to +6 degrees) and blue (-6 to -4 degrees) hours, each on/off (`sun.golden`, `sun.blue`). NOAA approximations, about a minute; polar day and night handled.
- W-OPT-6 Moon phase (`moon`): the moon drawn in its phase (mirrored in the southern hemisphere), phase name, percent lit, age, and the next new and full moon. Mean synodic month, within about half a day.
- W-OPT-7 Calculator (`calc`): four functions, percent, sign change and delete, pocket-calculator order.

### 4.8 Meeting lamp (W-MEET)

The device takes the place of the lamp controller of the `meeting-indicator` PC service (Teams call state). Built in by default (`CONFIG_DESK_WIDGET_MEETING`), off on the dashboard until switched on (`default_off`).

- W-MEET-1: The card shows a ring of 12 LEDs in the colour of the call state (green free, red in a call, yellow soon and ringing, blue and others as in the controller firmware, blinking where the lamp blinks), the state in words, microphone and speaker mute, and a mute button that sends `BTN MicToggle` to the PC. When the service sends `NEXT <json>` (its next-meeting snapshot: subject, local start, minutes until start, calendar stale), that subject and time replace the generic sentence. A lamp that does not know `NEXT` ignores the line.
- W-MEET-2: Transport is Bluetooth LE: a GATT server (NimBLE on the P4, controller on the C6 through ESP-Hosted HCI) with the lamp's service and RX/TX characteristics, advertised under the lamp's name (`meeting.name`, default `meeting-indicator`). Line protocol as the lamp: `SET <state>` and `HELLO 1` (answered `READY 1`) in, `BTN ...` out. Pairing is Just Works with bonding; writes need an encrypted link. `meeting.ble` switches it off.
- W-MEET-3: Without Bluetooth in the build, or without Bluetooth in the C6 firmware, the widget shows "Bluetooth unavailable" and nothing else is affected.
- Console: `meeting`, `meeting set <state>`, `meeting button`. The simulator shows the card with example data (no Bluetooth).
- W-MEET-4: The C6 shares one radio between Wi-Fi and BLE, so the link can go quiet for longer than BlueZ's default 420 ms supervision timeout and drop (HCI 0x08). Once encrypted, the display asks for a 6 s timeout at a 30-50 ms interval (Linux rejects intervals outside its own 30-50 ms range).
- Status: verified on hardware with the pre-flashed C6 (ESP-Hosted 2.12.9): Bluetooth over HCI works, the PC service pairs and gets `READY 1`. With the default timeout the link dropped within 2 min, even idle; with the 6 s timeout an idle link held for 6 min. Not yet tested for hours, or under Wi-Fi load. Since the C6 runs ESP-Hosted 3.1.0 (N-3) the display starts the C6's controller itself, which 2.x firmware never answered; advertising starts 150 ms after the link is up. The advertising interval is 546-760 ms instead of NimBLE's 30-60 ms default (W-MEET-4's shared radio). The PC connection has not been re-tested on 3.1.0.

---

## 5. UI and navigation

| ID | Requirement | Status |
|----|-------------|--------|
| U-1 | Landscape 1920 x 480 layout, widgets as horizontal cards. | Decided |
| U-2 | **Configurable number of pages** with **configurable widget order** (which widget on which page, and order). | Decided |
| U-3 | Page indicator dots. Pages switch by swiping left/right, with the next page sliding in (320 ms; the status strip stays put). Swipes that start on a settings sheet do not change the page. Tap on dots and auto-rotate are not decided. | Swipe and slide verified on the panel: 27-29 fps, the slide starts about 120 ms after the swipe. The slide is put together straight in the panel's frame buffers (`components/board/board_slide.c`); through LVGL it ran at 7-9 fps. When the background changes from left to right (an image, Aurora's gradient, Matrix's falling code) it stays still and the pages slide over it: the PPA lays both pages, drawn as pictures with transparency, over it in every frame. 27 fps; the slide starts about 210 ms after the swipe when the page left has not changed since the last slide (its picture is kept), about 400 ms when it has to be drawn again (a clock with a second hand); the old slide took about 220 ms on Aurora. Keeps about 5.5 MB of PSRAM while such a theme is shown. Open: dots, auto-rotate. |
| U-4 | Fully touch-driven settings with on-screen keyboard. | Partly implemented: settings sheet (gear button) with theme, brightness and weather place; place picker with on-screen keyboard (å ä ö); generated forms for the widgets' settings (mail and others). Wi-Fi: scan, pick a network, type its password (hidden networks still need the console). Time: last NTP sync, timezone picked as a city, NTP server. The text pages share one keyboard (`ui_keyboard.c`). Verified on the panel: scan, connect with a typed password, NTP sync after connecting. |
| U-5 | A single backlight level, set in settings. | Decided |
| U-6 | Screen schedule (Settings > Schedule): two sliders in quarter hours set when the screen stays lit. The rest of the day it goes dark 2 minutes after the last touch; a touch lights it again and does nothing else. The same time on both: lit all day (the default). Until the clock is set over NTP the screen stays lit. | Implemented (`main/backlight.c`, `main/schedule_sheet.c`); verified on the panel: dark 2 minutes after the last touch, a touch lights it without pressing anything. |

---

### 5.1 Themes (U-T)

| ID | Requirement | Status |
|----|-------------|--------|
| U-T1 | The user can select a theme that changes the look of every widget (colours, fonts, shapes, card style). Switching is live, no reboot. | Implemented (engine), selection by touch in the settings sheet, console `theme <name>`, or setting `ui.theme` |
| U-T2 | Themes are data: a const table in `components/ui/ui_theme.c`. All widgets use shared `lv_style_t`s that `ui_theme_apply()` rewrites in place, so adding a theme means adding one table row. | Implemented |
| U-T3 | Themes: Midnight (dark blue), Daylight (light, dark flaps), Amber (monospace, departure-board style, low glare for the evening), Aurora (violet gradient, glass cards), Paper (flat, high contrast), Clockwork (steampunk: brass and leather, serif type, rounded rivet-edged cards), Matrix (green phosphor on black, monospace, sharp edges). | Implemented, awaiting design feedback |
| U-T4 | Text uses Noto Sans / Noto Sans Mono / Noto Serif (SIL OFL) so Swedish characters render; icons use Material Icons (Apache 2.0) and Weather Icons (SIL OFL). Fonts are TrueType files embedded in flash and rendered by LVGL Tiny TTF. Licences: `components/ui/fonts/LICENSES.md`. | Implemented |
| U-T5 | The design can be reviewed without hardware: `cmake --build build --target shots` renders every theme, page and settings sheet to `tools/simulator/shots/*.png` with each widget's mock data (`widgets/<name>/preview.c`), using the same UI code as the firmware. | Implemented |
| U-T6 | The full app runs on a PC: `cmake --build build --target run` starts the real UI and the real data modules (weather, news, mail, settings) in an SDL window at the device size (1920 x 480), with mouse input as touch. It uses the internet and stores settings in `tools/simulator/sim_nvs.txt`. Spotify runs the same module as the device (login: see 4.3). Audio is printed, not played. | Implemented, first run verified (live weather, settings sheet opens on click) |

**Layout (1920 x 480):** 20 px margins and gaps, card area 1880 x 398, a 62 px bottom strip with the Wi-Fi indicator and page dots. Page 1: clock, weather, mail. Page 2: Spotify, news. The page layout is currently a static table (`PAGE_LAYOUT` in `ui.c`) and becomes a setting for U-2.

**Verified on hardware:** display output, landscape rotation (90 degrees), touch (polled over I2C, points rotated in `board.c`). **Not yet verified:** colours, rendering speed with the flex layouts and TrueType fonts, LVGL task stack headroom (raised to 20 KB, draw thread 16 KB), font cache size (96 entries, all themes together need about 60).

## 6. Settings

All settings are editable on the device and survive reboots.

Implementation: `components/settings` is a registry that owns no settings itself. Each owner (the network
code, the core display settings in `main/core_settings.c`, every widget) keeps its values in its own struct and
registers a group of rows describing the struct's fields: a dotted key, a type (text, integer, on/off, choice),
an allowed range, a label and a help text. The registry backs the serial console (`list`, `get`, `set`, `unset`),
the DESK.CFG import and the touch settings sheets, which are generated from the rows. So a new setting is one
struct field plus one row, in the code that uses it, and a widget that is not built has no settings at all.
Values are validated, stored in NVS and announced to listeners (for example `wifi.*` reconnects Wi-Fi,
`display.brightness` updates the backlight). Type `list` on the console for the current keys.

| Group | Settings |
|-------|----------|
| Network | Wi-Fi SSID and password, timezone, NTP server |
| Display | Backlight level, screen schedule, rotation (90/270), language is fixed English |
| Pages | Number of pages, widget order per page |
| Clock | 12/24 h, seconds, date format |
| Gmail | Account credentials/tokens, number of messages (default 5), refresh 1-59 min |
| Spotify | Client ID, refresh token, poll interval 1-599 s |
| Weather | Location(s), units, refresh interval |
| News | Feed list (default Google News SE), headlines per feed, refresh interval |
| Sound | Mail notification on/off, sound choice, volume, test button |
| System | Firmware versions (P4 and C6), OTA actions, reboot, factory reset |

Future: evening dimming to a lower level (D-2); the screen schedule (U-6) only turns it off.

---

## 7. Connectivity and updates

| ID | Requirement | Status |
|----|-------------|--------|
| N-1 | Wi-Fi through the ESP32-C6 using `esp_wifi_remote` + `esp_hosted` over SDIO; Bluetooth LE through the same link (only the Meeting widget, 4.8). | Decided |
| N-2 | All HTTPS APIs are called directly from the device; there is no backend server. | Decided |
| N-3 | The C6 firmware can be updated from the P4 over the ESP-Hosted OTA RPC (begin, write, end, activate): console `c6ota <http(s)://...bin | /sdcard/...bin>` (`components/net/net_cp_ota.c`). The image (the C6 app `.bin`, not the merged factory image) is checked to be an ESP32-C6 app, read whole into PSRAM, and sent with Wi-Fi stopped; then the C6 and the P4 restart. A failed transfer leaves the C6 on its old firmware. The C6 image is built from the same ESP-Hosted release as the host library (its `bleprph_wifi_coex` co-processor example: Wi-Fi and BLE over SDIO, 4 MB, two OTA slots). | Verified: the pre-flashed 2.12.9 updated to 3.1.0 |
| N-4 | At boot, log the C6 firmware version (also in `status`). The C6 came with ESP-Hosted 2.12.9, which links with the 3.1.0 host library but does not answer its version request (5 s lost at boot), its controller start or its signal-strength request, and does not tell it how large its bundled reads are. **Verified: the C6 now runs 3.1.0**, matching the host (no mismatch at boot, version read in 0.2 s, bundled reads negotiated). | Verified |
| N-5 | P4 firmware updates over HTTPS using the two OTA app slots. | Decided |
| N-6 | Wi-Fi reconnects automatically, to the strongest access point with the configured name (all-channel scan, sorted by signal: with a mesh it otherwise took the first one heard, at -80 dBm instead of -53). API failures never block the UI; widgets show stale data with an age indicator. | Decided; access point choice verified |
| N-7 | Memory for the network with the display running. ESP-Hosted takes every Wi-Fi frame buffer from internal DMA-capable RAM, and with the display little of that is free. TLS buffers, the Bluetooth stack's buffers and cJSON trees are in PSRAM, and 64 KB of internal RAM is kept in reserve. Received frames are copied out of their DMA buffers on arrival (`LWIP_L2_TO_L3_COPY`, into PSRAM when internal RAM is short): otherwise the three TLS handshakes at boot held all of them, about 1 KB of DMA RAM was left, and the network froze until they timed out (in 4 of 6 boots). The 3.x C6 firmware bundles frames into reads of up to 15.5 KB: one such buffer (internal; in PSRAM, reads failed their CRC while the display was busy), and a queue of 10 frames. Settings in `sdkconfig.defaults`. | Verified: 6 of 6 boots load weather and news within 2 s of getting an IP; 41 KB DMA RAM free |

---

## 8. Headless operation (R-HDL)

| ID | Requirement |
|----|-------------|
| R-HDL-1 | A missing or failing display must **not** abort boot. The board code logs the error and the rest of the firmware continues. (Currently the firmware reboots in a loop without the panel: to fix.) |
| R-HDL-2 | Wi-Fi, SNTP, data fetching, settings and audio all run with no display. |
| R-HDL-3 | Without a display, configuration and testing use a **USB serial console** with commands to set Wi-Fi, volume, sound, trigger a test notification, show status and C6 version. |
| R-HDL-4 | The UI layer is a consumer of the data layer, not a dependency of it. |

---

## 9. Non-functional requirements

- Reliability: runs for weeks without a reboot; watchdog enabled; heap and PSRAM use logged.
- Performance: smooth flip animation on the rotated 1920 x 480 surface; avoid tearing (triple-buffered partial refresh).
- Security: credentials stored in NVS; HTTPS with certificate validation; no secrets in logs or the repository.
- Maintainability: component-per-concern (`board`, `settings`, `audio`, `net`), one self-contained component per widget in `widgets/`; ESP-IDF 6.1.1 and locked component versions via `dependencies.lock`.

---

## 10. Deferred / future

- D-1 Home Assistant or other extra widgets ("etc.").
- D-2 Evening mode and scheduled dimming to a lower level (turning the screen off on a schedule is U-6).
- D-3 Optional setup web page or BLE provisioning for credentials.
- D-4 Flash encryption for stored tokens.
- D-5 Hardware-accelerated image decoding for album art.

---

## 11. Milestones

| # | Content | State |
|---|---------|-------|
| M1 | Project scaffold, board bring-up: display, touch, backlight, LVGL, test screen | Built and flashed. Panel shows the UI; touch works (GT9271 at 0x5D, polled). |
| M2 | Headless core: non-fatal display, settings (NVS), serial console, Wi-Fi via C6, C6 firmware version check, SNTP, ES8311 audio + notification sound | Built and flashed. Verified on hardware: headless boot, C6 link, ES8311 init, console. Wi-Fi connects through the C6 and the clock syncs over SNTP (verified on the guest network). Still to verify: audible output. Shared HTTPS client (`webclient`, Mozilla CA bundle) and `net_wait_ready()` (Wi-Fi and clock) are in place for all data modules. |
| M3 | Flip clock, page/widget framework, settings screens (the PC simulator, `tools/simulator`, runs the real UI) | Theme engine, widget cards, page framework and PC preview built; firmware builds. Needs the display to verify. Settings screens, flip animation and page configuration remain. |
| M4 | Weather, News widgets | Backends done and verified on hardware (data, settings, refetch on change, error handling). Widget UI follows M3. |
| M5 | Gmail widget + notification | Backend built (IMAP + app password, new-mail sound). Needs a test with a real account; widget UI follows M3. |
| M6 | Spotify widget | Module, card, controls, art cache and PC login helper built and flashed. Needs a Spotify developer app and a login to verify with a real account. |
| M7 | C6 and P4 OTA, polish, everything-configurable pass | Planned |

---

## 12. Open items

1. ~~Connect the display~~ Done: picture, rotation 90, touch at 0x5D, backlight controller at 0x45 found. Touch works. Swipes work (U-3). Remaining: check colours, and whether the backlight follows I2C 0x45 or the PWM pin.
2. Verify the audio pin map and ES8311 against the Guition schematic; confirm a speaker is attached.
3. ~~Check the C6 firmware version~~ Done: 2.12.9, OTA RPC supported. ~~Try an actual C6 OTA~~ Done: updated to 3.1.0 with `c6ota` (N-3).
4. ~~Gmail scopes~~ Decided: IMAP with app password. Open: "unread" currently counts every unread message in the Inbox, including the Promotions/Social tabs; decide whether to restrict to the Primary tab.
5. Check current Spotify developer-app requirements.
6. Decide the page-switching gesture (U-3).
7. Confirm the news default URL (W-NEWS-3).
8. Define the future evening-mode schedule (D-2).

# DeskCompanion

An always-on desk dashboard: a wide landscape screen with glanceable widgets (Gmail, Spotify,
weather, news, clocks, a calendar and a few small tools). It runs on an ESP32-P4 board with
an 8.8" DSI touch display, and it can also run on your PC for development.

The firmware is written for ESP-IDF 6.1.1 with LVGL 9.6. The UI is English. Every setting can be
changed on the touch screen, on the serial console, or from a `DESK.CFG` file on a uSD card.

- Requirements, hardware and decisions: [`docs/REQUIREMENTS.md`](docs/REQUIREMENTS.md)
- Writing a widget, in full: [`widgets/README.md`](widgets/README.md)

## Hardware

| Part | What |
|------|------|
| Board | Guition JC-ESP32P4-M3-DEV: ESP32-P4 (chip revision v1.3, 32 MB PSRAM, 16 MB flash) |
| Wi-Fi | ESP32-C6 co-processor over ESP-Hosted (Wi-Fi only) |
| Display | Waveshare 8.8" DSI touch, 480 x 1920 native, mounted sideways (1920 x 480 UI) |
| Storage | microSD card (FAT32), used for the album-art cache and `DESK.CFG` |
| Audio | ES8311 codec, sounds for new mail |

The display is not connected yet, so the firmware runs headless (the serial console and the data
modules work without it). The UI is checked in the PC simulator.

## Widgets

Each widget is a folder in `widgets/` with its own on/off switch, `CONFIG_DESK_WIDGET_<NAME>`.

| Widget | Switch | What it shows |
|--------|--------|---------------|
| Clock | `CLOCK` | Flip clock with the date and week |
| Analogue clock | `ANALOG` | A dial clock in several styles |
| Weather | `WEATHER` | Now and the next days for your place |
| Mail | `MAIL` | Unread Gmail messages |
| Spotify | `SPOTIFY` | Now playing with cover art, playback buttons and the queue |
| News | `NEWS` | Latest headlines from your feeds |
| World clock | `WORLDCLOCK` | The time in three cities of your choice |
| Calendar | `CALENDAR` | This month or this week, with week numbers |
| Stopwatch | `STOPWATCH` | Start, stop and lap times |
| Sun | `SUN` | Sun times, day length and golden hours |
| Moon | `MOON` | Today's moon and the next full and new moon |
| Calculator | `CALC` | A simple calculator on the dashboard |

Turn widgets on or off with `idf.py menuconfig` (Component config), or in `sdkconfig.defaults`
(for example `CONFIG_DESK_WIDGET_SPOTIFY=n`, then delete `sdkconfig` so it takes effect). A widget
that is off is not compiled, and its settings and console commands do not exist.

## Build and flash

LVGL is a git submodule (`vendor/lvgl`): a fork of LVGL 9.6 with rendering speedups, described in
its `README_DESK_COMPANION.md`. Clone with `git clone --recursive`, or run
`git submodule update --init` in an existing clone.

### Option 1: Docker (nothing to install but Docker)

```sh
docker compose run --rm build           # idf.py build
docker compose run --rm flash           # build and flash
docker compose run --rm monitor         # serial monitor (Ctrl+] quits)
docker compose run --rm flash-monitor   # build, flash, monitor
docker compose run --rm idf menuconfig  # any idf.py command without the board
docker compose run --rm shell           # bash with the board's port (erase-flash, esptool, ...)
```

The board's port is `/dev/ttyACM0` unless you set another one:

```sh
ESPPORT=/dev/ttyACM1 docker compose run --rm flash
```

If your user IDs are not 1000, export `HOST_UID=$(id -u) HOST_GID=$(id -g)` first so the build
files belong to you.

### Option 2: ESP-IDF on the host

Install ESP-IDF v6.1.1 (the version in `compose.yaml` and `dependencies.lock`), then:

```sh
. $IDF_PATH/export.sh
idf.py set-target esp32p4        # first time only
idf.py build
idf.py -p /dev/ttyACM0 flash monitor
```

### Chip revision

`sdkconfig.defaults` builds for ESP32-P4 revision below 3.0 (`CONFIG_ESP32P4_SELECTS_REV_LESS_V3`).
Check your chip with `esptool chip-id`. If it reports v3.x, remove that line before building.

### Partitions

16 MB flash: two OTA app slots of 4 MB each, a 7.9 MB `storage` partition (LittleFS), and NVS for
settings. See `partitions.csv`.

## Configuration

There are three places to configure the device.

### 1. Build-time (`sdkconfig.defaults`, `menuconfig`)

Target, PSRAM, LVGL and logging options, the default backlight level
(`CONFIG_DESK_DEFAULT_BRIGHTNESS`), the display and touch pins under `components/board`, and the
widget switches. Changes in `sdkconfig.defaults` take effect after deleting `sdkconfig`.

### 2. On the device (touch screen and serial console)

The gear button on the status strip opens Settings: theme, brightness, the place for weather, sun
and moon, the dashboard layout, and the settings of each widget. The serial console is the USB
Serial/JTAG port at 115200 baud; type `help` at the `desk>` prompt. Useful commands:

| Command | What it does |
|---------|--------------|
| `list` | All settings, with their values and allowed ranges |
| `get <key or prefix>` / `set <key> <value>` / `unset <key>` | Read, change, or reset a setting |
| `wifi <ssid> [password]` | Shortcut for the Wi-Fi settings |
| `status` | Device, network, time and settings status |
| `theme [name]` | List themes or switch |
| `sd` | uSD status; `sd mount`, `sd unmount`, `sd test`, `sd import` |
| `weather`, `news`, `mail`, `spotify` | Show a widget's state; `refresh` fetches again |
| `factory_reset` | Erase all settings and reboot |

The setting names are the same everywhere: in `list`, in `DESK.CFG`, and in `set`.

Common settings:

| Key | Meaning |
|-----|---------|
| `wifi.ssid`, `wifi.pass` | Wi-Fi network and password |
| `time.tz` | POSIX timezone, for example `CET-1CEST,M3.5.0,M10.5.0/3` |
| `time.ntp` | NTP server |
| `display.brightness` | Backlight in percent |
| `ui.theme` | Look of the interface |
| `ui.backgrounds` | Background image per theme, `Midnight=lake.jpg;Aurora=sky.jpg` (see below) |
| `location.name`, `location.country` | Your place (weather, sun, moon) |
| `mail.user`, `mail.pass`, `mail.count`, `mail.refresh_min` | Gmail address, app password, messages listed, check interval in minutes |
| `news.feeds`, `news.count`, `news.refresh_min` | Feed URLs (space separated), headlines per feed, update interval |
| `spotify.client_id`, `spotify.refresh_token`, `spotify.poll_s` | Spotify app and login, poll interval in seconds |

Each widget also has settings of its own. `list` shows them all.

### 3. From a file on the uSD card (`DESK.CFG`)

Copy `tools/DESK.CFG.example` to the root of a FAT32 microSD card as `DESK.CFG`, and fill in the
values you need. The device reads it at boot, from Settings > Mail or Spotify > Import from SD
card, or with `sd import`. Each value is saved, then the file is deleted from the card. If a line
is rejected, the file is renamed to `DESK.ERR` and the serial log names the line.

The file holds passwords and tokens. The repository ignores `DESK.CFG` and `DESK.ERR`; keep the
card out of shared drives.

### Background images

Each theme can show a picture instead of its own background. Put JPEG files in a folder named
`backgrounds` at the root of the uSD card, then choose one in Settings > Theme > Background; the
choice is for the current theme, so every theme can have its own. Images of any size work: they
are scaled to cover the 1920 x 480 screen and centred, and what sticks out is cropped, so a wide
panorama fits best. Only JPEG is read (not PNG). The cards stay on top: opaque in most themes,
see-through in Aurora. A background image costs about a fifth more time per full redraw (page or
theme change); the clock ticking is not affected.

### Setting up Spotify

Spotify needs a Premium account and a developer app. The device stores only a refresh token, and no
client secret.

1. Create an app at <https://developer.spotify.com/dashboard>. Add the redirect URI
   `http://127.0.0.1:8888/callback`, and copy the Client ID.
2. Run the login helper (standard library only, no install needed):
   ```sh
   python3 tools/spotify_login.py <client_id>                 # prints the console commands
   python3 tools/spotify_login.py <client_id> --sd /path/to/card   # writes DESK.CFG for the card
   python3 tools/spotify_login.py <client_id> --sim           # settings for the PC simulator
   ```
   The script opens the Spotify login in your browser and waits for the redirect.
3. Put the values on the device with `DESK.CFG`, or with `set spotify.client_id ...` and
   `set spotify.refresh_token ...` on the console, then `spotify refresh`.

Spotify limits apps in Development Mode to five users, and some endpoints are restricted. See
the notes in `docs/REQUIREMENTS.md`.

### Gmail

Create a Google app password (<https://myaccount.google.com/apppasswords>, needs two-step
verification) and use it as `mail.pass`. The normal account password does not work.

## PC simulator

The simulator runs the same UI and the same widgets in an SDL window at the device size
(1920 x 480). Touch is the mouse. It uses the internet, and it stores its settings in
`tools/simulator/sim_nvs.txt` (ignored by git).

Requirements: `gcc`, `make`, `python3`, `pkg-config`, SDL2, libcurl, libcjson, libjpeg and OpenSSL.
Add `dosfstools` for `sdimage`, and ImageMagick for `shots`.

```sh
make -C tools/simulator                     # build build/simulator
make -C tools/simulator run                 # build and start it
make -C tools/simulator sdimage             # create an empty FAT32 card image (build/sd.img)
make -C tools/simulator run SD=build/sd.img # start with that card image
make -C tools/simulator shots               # screenshots of every screen and theme in shots/
SIM_SHOTS_RGB565=160 make -C tools/simulator shots  # the same, drawn as on the device (RGB565, strips)
```

You can also create a writable FAT32 card image from the configured firmware CMake build:

```sh
cmake --build build --target sdimage        # creates build/sd.img (128 MiB)
mmd -i build/sd.img ::/backgrounds          # create once; requires mtools
mcopy -i build/sd.img /path/to/photo.jpg ::/backgrounds/
mdir -i build/sd.img ::/backgrounds/
make -C tools/simulator run SD=../../build/sd.img
```

Stop the simulator before editing the image. The `sdimage` target keeps an existing image
and its files, including across firmware clean builds. Set the CMake cache variables
`DESK_SD_IMAGE` and `DESK_SD_SIZE_MB` to change the path or initial size (minimum 64 MiB).
Size changes apply only when creating a new image. Use short filenames such as `PHOTO.JPG`
when long filename support is disabled in `sdkconfig`.

The simulator builds the widgets that are switched on in `sdkconfig.defaults` and `sdkconfig`. It
has stand-ins for hardware and ESP-IDF parts (display, Wi-Fi, audio, SD card, JPEG decoder). A
widget that needs something the simulator cannot provide is marked as device-only.

## Writing a widget

A widget is one folder in `widgets/` that holds all of its code: the card, its service, its
settings, its console commands and its screenshot data. The core in `components/` and `main/`
knows no widget by name. Widgets register themselves when the firmware starts.

The short version (the full guide is [`widgets/README.md`](widgets/README.md), and `mail/` is a
complete example):

1. **Create the folder** `widgets/<name>/` with these files:

   | File | Purpose |
   |------|---------|
   | `Kconfig` | `config DESK_WIDGET_<NAME>`, `bool`, `default y`, and a help text |
   | `CMakeLists.txt` | Compiles the sources only when the switch is on, with `WHOLE_ARCHIVE` |
   | `<name>.c`, `<name>.h` | The service: a task that fetches data and hands it to the card |
   | `<name>_card.c` | The card and its `ui_widget_t` descriptor |
   | `<name>_settings.c` | Settings (typed struct and field list), and the settings card if needed |
   | `<name>_console.c` | Console commands (optional) |
   | `preview.c` | Mock data for the screenshots, built by the simulator only |

2. **Describe the widget** in the card file:

   ```c
   static const ui_widget_t s_widget = {
       .name = "mail",            /* the folder name */
       .title = "Mail",
       .description = "Unread Gmail messages",
       .order = 30,               /* place in the default layout */
       .weight = 33,              /* share of the page width */
       .min_w = 440,
       .create = mail_create,     /* build the card, "no data yet" state */
       .update = mail_update,     /* optional: receives data by topic */
       .start = mail_start,       /* optional: start the service */
       .console = mail_console,   /* optional */
       .settings = &mail_settings_page, /* optional */
   };
   UI_WIDGET_REGISTER(s_widget)
   ```

3. **Get data to the card.** The service fetches in its own task, then calls `ui_lock()`,
   `ui_publish("mail", &data)` and `ui_unlock()`. The card code runs on the LVGL task with the lock
   held, so it must never block: no network and no file access there.

4. **Describe the settings.** Each setting is a typed field in the widget's struct, registered with
   `SETTINGS_GROUP` and `SETTINGS_REGISTER`. Its keys then work in `list`, `set`, `DESK.CFG` and the
   generated settings sheet. Keys start with the group name, and `nvs_key` must never change once it
   has been released.

5. **Add the screenshot data** in `preview.c` with `UI_PREVIEW_REGISTER`, so `make -C tools/simulator
   shots` shows a filled card.

6. **Build and look.** Run `idf.py build` (or `docker compose run --rm build`), then
   `make -C tools/simulator shots`, and check the card, its settings card and its sheet. The new
   widget appears in Settings > Dashboard. If it fits next to the others, it goes on the last page.

Rules that matter: keep widgets self-contained, put shared services in `components/`, do not block
on the LVGL task, and use `ui_time()` for anything that shows a time, so the screenshots stay
reproducible.

## Repository layout

```
components/   shared services: settings, ui (widget API), net, webclient, location, audio, sdcard, board
widgets/      one folder per widget (see above)
main/         startup, console, uSD import (DESK.CFG), the bridge to the UI
tools/        simulator (PC build), spotify_login.py, DESK.CFG.example
vendor/       esp_lvgl_adapter 0.8.0 with local changes (see its README_LOCAL.md), and
              lvgl: submodule, LVGL 9.6 with rendering speedups (see its README_DESK_COMPANION.md)
docs/         REQUIREMENTS.md: goals, hardware, decisions and milestones
```

## Status

The firmware boots headless, connects to Wi-Fi through the C6, and runs the data widgets. The
Spotify widget reads now playing and the queue, and sends playback commands. The album art is
cached on a microSD card (not yet tested with a real card). The dashboard UI has been checked in
the simulator; it has not yet been checked on the panel. `docs/REQUIREMENTS.md` lists the open items.

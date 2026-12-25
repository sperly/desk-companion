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
| Wi-Fi, Bluetooth | ESP32-C6 co-processor over ESP-Hosted (Wi-Fi; Bluetooth LE for the Meeting widget) |
| Display | Waveshare 8.8" DSI touch, 480 x 1920 native, mounted sideways (1920 x 480 UI) |
| Storage | microSD card (FAT32), used for the album-art cache and `DESK.CFG` |
| Audio | ES8311 codec, sounds for new mail |

The panel needs its own 5 V lead (at least 0.43 A) besides the DSI ribbon. Without a display the
firmware runs headless (the serial console and the data modules work without it), and the UI can
also be checked in the PC simulator.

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
| Meeting | `MEETING` | A Teams call lamp: a ring of 12 LEDs, driven over Bluetooth by a PC (starts switched off) |

Turn widgets on or off with `cmake --build build --target menuconfig` (Component config), or in `sdkconfig.defaults`
(for example `CONFIG_DESK_WIDGET_SPOTIFY=n`, then delete `sdkconfig` so it takes effect). A widget
that is off is not compiled, and its settings and console commands do not exist.

## Build and flash

LVGL is a git submodule (`vendor/lvgl`): a fork of LVGL 9.6 with rendering speedups, described in
its `README_DESK_COMPANION.md`. Clone with `git clone --recursive`, or run
`git submodule update --init` in an existing clone.

Everything is built with CMake from the top folder: the firmware, the PC simulator and the
simulator's SD card image.

```sh
cmake -B build                            # configure, once (add -G Ninja if you have it)
cmake --build build                       # firmware and simulator
cmake --build build --target flash        # build and flash the board
```

| Target | What it does |
|--------|--------------|
| `firmware` | Build the firmware (part of the default target) |
| `flash` | Build and flash |
| `monitor` | Serial monitor (Ctrl+] quits) |
| `flash-monitor` | Build, flash, then monitor |
| `menuconfig` | Edit the firmware configuration (`sdkconfig`) |
| `size` | Firmware size summary |
| `erase-flash` | Erase the whole flash, settings included |
| `idf-shell` | Bash with ESP-IDF and the board's port, for anything else (Docker only) |
| `simulator`, `run`, `run-sd`, `shots` | PC simulator, see [PC simulator](#pc-simulator) |
| `sdimage` | Empty FAT32 card image for the simulator |

The firmware targets run `idf.py` in one of two places:

- **Docker** (nothing to install but Docker): the `espressif/idf:v6.1.1` container. This is the
  default when ESP-IDF is not set up in the shell.
- **ESP-IDF on the host**: install ESP-IDF v6.1.1 and run `. $IDF_PATH/export.sh` before
  configuring and building. This is the default when `IDF_PATH` is set at configure time.

Settings are CMake cache variables, for example `cmake -B build -DDESK_PORT=/dev/ttyACM1`:

| Variable | Default | Meaning |
|----------|---------|---------|
| `DESK_IDF` | `host` or `docker` | Where `idf.py` runs |
| `DESK_PORT` | `/dev/ttyACM0` (or `$ESPPORT`) | The board's serial port |
| `DESK_IDF_IMAGE` | `espressif/idf:v6.1.1` | Container image; keep it in step with `dependencies.lock` |
| `DESK_FIRMWARE_DIR` | `build/firmware` | ESP-IDF build tree of the firmware |
| `DESK_SIMULATOR` | `ON` | Build the PC simulator |
| `DESK_SD_IMAGE`, `DESK_SD_SIZE_MB` | `build/sd.img`, `128` | Simulator card image and its size |

The firmware has its own ESP-IDF build tree in `build/firmware`. To run another `idf.py` command,
use `idf.py -B build/firmware <command>` on the host, or the `idf-shell` target. Do not point
`idf.py` at `build/` itself; that is the CMake build. If `build/` comes from an older checkout,
where it was the ESP-IDF tree, delete it once before `cmake -B build`.

### Chip revision

`sdkconfig.defaults` builds for ESP32-P4 revision below 3.0 (`CONFIG_ESP32P4_SELECTS_REV_LESS_V3`).
Check your chip with `esptool chip-id` (in Docker: from the `idf-shell` target). If it reports
v3.x, remove that line before building.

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

The gear button on the status strip opens Settings: theme, brightness, Wi-Fi, time, the place for
weather, sun and moon, the dashboard layout, and the settings of each widget. Settings > Wi-Fi lists
the networks nearby: tap one and type its password on the screen. Settings > Time shows when the
clock was last set over NTP, and has the timezone (a city on a wheel) and the NTP server. Networks
that hide their name are set with the `wifi` command below. The serial console is the USB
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
| `meeting` | Bluetooth link and call state; `meeting set <state>` and `meeting button` try the card without a PC |
| `factory_reset` | Erase all settings and reboot |

The setting names are the same everywhere: in `list`, in `DESK.CFG`, and in `set`.

Common settings:

| Key | Meaning |
|-----|---------|
| `wifi.ssid`, `wifi.pass` | Wi-Fi network and password |
| `time.tz` | POSIX timezone, for example `CET-1CEST,M3.5.0,M10.5.0/3` (Settings > Time sets it from a city) |
| `time.ntp` | NTP server |
| `display.brightness` | Backlight in percent |
| `display.on_from`, `display.on_until` | When the screen stays lit, minutes after midnight (420 = 07:00); outside those hours it goes dark 2 minutes after the last touch. The same for both = lit all day (Settings > Schedule) |
| `ui.theme` | Look of the interface |
| `ui.backgrounds` | Background image per theme, `Midnight=lake.jpg;Aurora=sky.jpg` (see below) |
| `ui.aurora.bg`, `ui.aurora.bg2`, `ui.aurora.card`, `ui.aurora.text`, `ui.aurora.accent`, `ui.aurora.accent2` | Aurora's colours, `#RRGGBB`, empty = as designed (see below) |
| `ui.aurora.glass` | How see-through Aurora's widgets are, 0-100 % |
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

Each theme can show a picture instead of its own background. Put JPEG, PNG, BMP or GIF files in a
folder named `backgrounds` at the root of the uSD card, then choose one in Settings > Theme >
Background; the choice is for the current theme, so every theme can have its own. Pictures are
scaled to cover the 1920 x 480 screen and centred, and what sticks out is cropped, so a wide
panorama fits best. JPEG photos can be any size, except progressive JPEGs. PNG, BMP, GIF and
progressive JPEG can have at most as many pixels as the screen (1920 x 480, about 0.9 megapixels;
1280 x 720 is fine too), and a larger one is refused with its size shown in Settings. A GIF shows its first frame only, and transparent parts of a PNG
are not see-through. The cards stay on top: opaque in most themes, see-through in Aurora. A
background image costs about a fifth more time per full redraw (page or theme change); the clock
ticking is not affected.

### Aurora's colours

While Aurora is the theme, the Background button in Settings > Theme becomes an Aurora button.
Its sheet sets six colours: the left and right ends of the background gradient, the widgets'
cards, the text, and two highlights (the first for the clock hand, icons, buttons and selections,
the second for the small weather icons). Tap a colour, then a ready colour or the hue, saturation
and brightness sliders; a slider saves when you let go. Default puts one colour back, Reset all
puts back everything. The same sheet sets the glass, how see-through the widgets are (0 % solid,
100 % none), and Aurora's background image, which takes the place of the gradient.

Colours that go with the ones you pick follow along: with a new background the dividers, the
flip-clock flaps and (unless they have a colour of their own) the widgets take on its hue at the
same lightness; the widgets' borders are a lighter shade of their colour; the dimmer text is mixed
from the text and widget colours; and text on a highlighted button turns dark or light to stay
readable.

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

### Meeting lamp (Bluetooth)

The Meeting widget is a call-status lamp for the
[meeting-indicator](https://github.com/sperly/meeting-assistant) PC service, which watches Teams.
The DeskCompanion takes the place of its lamp controller and speaks the same protocol. The PC finds the
device over Bluetooth LE and sends the state; the card shows it as a ring of 12 LEDs (green free,
red in a call, blinking for an incoming call, and so on) with the state in words. The service also
sends its next meeting (subject, start time and how soon) as one `NEXT` line, and the card shows
that under the state. The mute button on the card sends the press back to the PC.

1. Switch the widget on: Settings > Dashboard. It is off by default, and it is built in
   (`CONFIG_DESK_WIDGET_MEETING`). Bluetooth needs the options at the end of `sdkconfig.defaults`;
   delete `sdkconfig` once so they apply.
2. On the PC, in the meeting-indicator `config.toml`, set `transport = "ble"` and `name` under
   `[ble]` to the Bluetooth name of the device (Settings > Meeting; default `meeting-indicator`,
   which is also the default of the service).
3. Start the service. The first connection pairs with Just Works (no code), and the bond is kept in
   flash; the card shows "Connected".

The Bluetooth radio is the ESP32-C6, so its ESP-Hosted firmware must have Bluetooth enabled (HCI
over the same link as Wi-Fi). Without it the card says "Bluetooth unavailable"; Wi-Fi is not
affected. The PC simulator has no Bluetooth and shows the card with example data.

## PC simulator

The simulator runs the same UI and the same widgets in an SDL window at the device size
(1920 x 480). Touch is the mouse. It uses the internet, and it stores its settings in
`tools/simulator/sim_nvs.txt` (ignored by git).

Requirements: a C compiler, `cmake`, `python3`, `pkg-config`, SDL2, libcurl, libcjson, libjpeg and
OpenSSL. Add `dosfstools` for `sdimage`, and ImageMagick for `shots`. If a library is missing, the
configure step says so and leaves the simulator out; the firmware targets still work.

```sh
cmake --build build --target simulator      # build build/simulator
cmake --build build --target run            # build and start it
cmake --build build --target run-sd         # start with the card image (created if missing)
cmake --build build --target shots          # screenshots of every screen and theme in tools/simulator/shots/
THEME=Aurora cmake --build build --target shots          # one theme only
SIM_SHOTS_RGB565=160 cmake --build build --target shots  # drawn as on the device (RGB565, strips)
```

The card image is a writable FAT32 file, `build/sd.img` (128 MiB). Edit it with mtools:

```sh
cmake --build build --target sdimage        # create it without starting the simulator
mmd -i build/sd.img ::/backgrounds          # create once
mcopy -i build/sd.img /path/to/photo.jpg ::/backgrounds/
mdir -i build/sd.img ::/backgrounds/
```

Stop the simulator before editing the image. The `sdimage` target keeps an existing image
and its files; neither `clean` nor a firmware rebuild removes it. Set `DESK_SD_IMAGE` and
`DESK_SD_SIZE_MB` to change the path or initial size (minimum 64 MiB). A path to an existing
image, such as a `dd` dump of a real card, is used as it is. Size changes apply only when
creating a new image. Use short filenames such as `PHOTO.JPG` when long filename support is
disabled in `sdkconfig`.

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

5. **Add the screenshot data** in `preview.c` with `UI_PREVIEW_REGISTER`, so the `shots` target
   shows a filled card.

6. **Build and look.** Run `cmake --build build` (firmware and simulator), then
   `cmake --build build --target shots`, and check the card, its settings card and its sheet. The new
   widget appears in Settings > Dashboard. If it fits next to the others, it goes on the last page.

Rules that matter: keep widgets self-contained, put shared services in `components/`, do not block
on the LVGL task, and use `ui_time()` for anything that shows a time, so the screenshots stay
reproducible.

## Repository layout

```
components/   shared services: settings, ui (widget API), net, webclient, location, audio, sdcard, board
widgets/      one folder per widget (see above)
main/         startup, console, uSD import (DESK.CFG), the bridge to the UI
tools/        simulator (PC build), cmake (firmware targets, SD image), spotify_login.py, DESK.CFG.example
vendor/       esp_lvgl_adapter 0.8.0 with local changes (see its README_LOCAL.md), and
              lvgl: submodule, LVGL 9.6 with rendering speedups (see its README_DESK_COMPANION.md)
docs/         REQUIREMENTS.md: goals, hardware, decisions and milestones
```

## Status

The firmware drives the display, connects to Wi-Fi through the C6, and runs the data widgets. The
Spotify widget reads now playing and the queue, and sends playback commands. The album art is
cached on a microSD card (not yet tested with a real card). The dashboard UI has been checked in
the simulator and runs on the panel with touch. `docs/REQUIREMENTS.md` lists the open items.

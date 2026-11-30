# Dashboard widgets

Each folder here is one widget and holds **all** of its code: the dashboard card, the
service that fetches its data, its settings, its settings sheet, its console commands
and mock data for the screenshots. The core (`components/`, `main/`) knows no widget by
name. Widgets register themselves when the firmware starts, so adding one is a matter of
dropping its folder (or a git clone of its repo) in here.

```
widgets/
  enabled.py          which widgets are on, for the PC simulator build
  clock/  analog/  weather/  mail/  spotify/  news/  worldclock/
  calendar/  stopwatch/  sun/  moon/  calc/  meeting/
```

Shared services a widget may use live in `components/`: `settings`, `ui` (the widget API),
`net`, `webclient` (HTTPS), `location` (the device's place, set once in Settings >
Location, used by weather, sun and moon), `audio` and `sdcard`.

Each folder is its own ESP-IDF component (the root `CMakeLists.txt` lists `widgets` in
`EXTRA_COMPONENT_DIRS`), named after the folder.

## Choosing which widgets are built

Every widget has a switch, `CONFIG_DESK_WIDGET_<FOLDER>`, from its own `Kconfig`. To change one:

- run `cmake --build build --target menuconfig` and find the widget under Component
  config, or
- add the line to `sdkconfig.defaults` and delete `sdkconfig` so it's applied, for example
  `CONFIG_DESK_WIDGET_SPOTIFY=n`.

A widget that is switched off leaves nothing behind. Its sources aren't compiled, its
managed dependencies (for example the JPEG decoder of Spotify) aren't downloaded or
linked, and its settings, settings card, console commands and DESK.CFG keys don't exist.
DESK.CFG lines for a widget that isn't built are skipped with a warning.

The simulator (`tools/simulator`) builds the same widgets as the firmware, reading the
same `sdkconfig.defaults` and `sdkconfig`.

## Anatomy of a widget

Taking `mail/` as the example:

| file              | what                                                                     |
|-------------------|--------------------------------------------------------------------------|
| `Kconfig`         | `DESK_WIDGET_MAIL` and any build-time defaults of the widget             |
| `CMakeLists.txt`  | the component; compiles the sources only when the widget is on           |
| `idf_component.yml` | optional: managed dependencies, on the same condition                  |
| `mail.h`, `mail.c`| the service: a task that fetches data and pushes it to the card          |
| `mail_card.c`     | the card and the `ui_widget_t` descriptor                                |
| `mail_settings.c` | the settings group (typed struct) and the settings page                  |
| `mail_console.c`  | the `mail` console command                                               |
| `preview.c`       | mock data for the screenshots; built by the simulator only               |
| `DEVICE_ONLY`     | optional, empty: leave the widget out of the simulator build             |

File names are free; only `preview.c` is special (the firmware build doesn't list it). A `device/` subfolder is the other: the simulator skips it, see the end of "Screenshots".

### Kconfig

```
config DESK_WIDGET_MAIL
    bool "Mail widget"
    default y
    help
        Unread Gmail messages ...
```

The name must be `DESK_WIDGET_` plus the folder name in capitals. Use `menuconfig`
with an `if DESK_WIDGET_MAIL ... endif` block when the widget has options of its own.

### CMakeLists.txt

```cmake
set(srcs)
if(CONFIG_DESK_WIDGET_MAIL)
    set(srcs "mail_card.c" "mail.c" "mail_settings.c" "mail_console.c")
endif()

idf_component_register(
    SRCS ${srcs}
    PRIV_REQUIRES ui lvgl__lvgl settings net webclient audio console log freertos esp-tls mbedtls
    WHOLE_ARCHIVE
)
```

- Only `SRCS` may depend on the switch. ESP-IDF collects the requirements before it reads
  the config, so `REQUIRES`/`PRIV_REQUIRES` must be unconditional. That costs nothing: a
  component without sources adds nothing to the firmware.
- `WHOLE_ARCHIVE` is required. Nothing calls into a widget by name, so without it the
  linker would drop the registration constructors and the widget would silently vanish.
- Managed components go in `idf_component.yml` with a rule, so they're fetched and
  linked only when the widget is on:

  ```yaml
  dependencies:
    espressif/cjson:
      version: "^1.7"
      rules:
        - if: "$CONFIG{DESK_WIDGET_WEATHER} == True"
  ```

### The descriptor

```c
#include "ui_widget.h"

static const ui_widget_t s_widget = {
    .name = "mail",                  /* the folder name; used in the ui.layout setting */
    .title = "Mail",                 /* Settings > Dashboard */
    .description = "Unread Gmail messages",
    .order = 30,                     /* place in Settings and in the default layout */
    .weight = 33,                    /* share of the page width next to other cards */
    .min_w = 440,                    /* narrowest width that still looks right */
    .max_w = 0,                      /* widest it should get, 0 = no limit (the calculator: 640) */
    .default_off = false,            /* true: built, but on the dashboard only once switched on */
    .create = mail_create,           /* build the card once, in its "no data yet" state */
    .update = mail_update,           /* optional: data on a topic */
    .tick = NULL,                    /* optional: once a second */
    .start = mail_start,             /* optional: start the service (also without a display) */
    .console = mail_console,         /* optional: register console commands */
    .settings = &mail_settings_page, /* optional: a card on the Settings screen */
};
UI_WIDGET_REGISTER(s_widget)
```

The core calls `start` once the network is set up, and `console` when the serial
console starts. Orders in use: clock 10, analog 12, weather 20, mail 30, spotify 40,
news 50, worldclock 60, calendar 70, stopwatch 80, sun 90, moon 95, calc 100, meeting 25.

A widget with `default_off` is left out of the default layout: it appears on the
dashboard once switched on in Settings > Dashboard. Use it for widgets that not everyone
wants; the dashboard of an existing device doesn't change when one is added.

### Getting data to the card

The service runs in its own task and hands its data over under the LVGL lock:

```c
void mail_card_push(void)            /* called by the service after each fetch */
{
    mail_data_t d;
    mail_get(&d);                    /* consistent copy of the service's data */
    if (ui_lock()) {                 /* false without a display: just skip */
        ui_publish("mail", &d);
        ui_unlock();
    }
}
```

Every widget's `update(topic, data)` gets the call; ignore the topics you don't use.
Two topics come from the core: `"theme"` after a theme switch (re-apply styles of your
own, such as a font at a size `g_st` doesn't have) and `"time"` (the screenshots' fixed
time). For anything shown as a time or date, use `ui_time()` instead of `time(NULL)`, so
the screenshots show the fixed time.
The pointer is valid only during the call, so copy what you need. `create` should pull
the current data itself (from the service's getter), because cards are rebuilt when the
layout or theme changes. `data` may be NULL, meaning "nothing yet".

Card functions run on the LVGL task with the lock held. Never block in them: no network
or file access. Build from the shared styles in `g_st` and the helpers in `ui_widget.h`
(`ui_card_create`, `ui_card_header`, `ui_label_line`, `ui_row`, ...) so a theme switch
restyles the card with everything else. `ui_card_header` takes a Material icon (`IC_*`),
a weather icon as `WI_* | UI_ICON_WX`, or 0 for none; the icon fonts are subsets, so a new
icon means regenerating them (see `components/ui/fonts/LICENSES.md`). Graphics such as a
dial are drawn in an `LV_EVENT_DRAW_MAIN` handler with LVGL's draw functions and the
current theme's colours (`ui_theme_current()`); see `analog/` and `moon/`.

A setting changed from the console or a sheet calls listeners in the task that changed
it. Don't touch LVGL there: set a flag and act on it in `tick` (see `sun/`).

### Settings

The settings component owns no settings; it collects the groups that code registers.
A widget keeps its values in its own struct and describes the fields:

```c
#include "settings.h"

static mail_cfg_t s_cfg;
static const setting_def_t s_defs[] = {
    { .key = "mail.user", .label = "Gmail address", .help = "Gmail address",
      .type = SETTING_STR, .max = 63, .flags = SETTING_REQUIRED,
      .nvs_key = "mail_user", SETTING_FIELD(mail_cfg_t, user) },
    { .key = "mail.pass", .label = "App password", .type = SETTING_STR, .max = 63,
      .flags = SETTING_SECRET | SETTING_REQUIRED,
      .nvs_key = "mail_pass", SETTING_FIELD(mail_cfg_t, pass) },
    { .key = "mail.count", .label = "Messages", .type = SETTING_INT, .min = 1, .max = 10,
      .def_int = 5, .nvs_key = "mail_count", SETTING_FIELD(mail_cfg_t, count) },
};
static const settings_group_t s_group = SETTINGS_GROUP("mail", "Mail", s_cfg, s_defs);
SETTINGS_REGISTER(s_group)

void mail_settings(mail_cfg_t *out) { settings_read(&s_group, out); }
```

That's all it takes for the keys to work on the console (`list`, `get`, `set`, `unset`)
and in DESK.CFG. Rules:

- Keys start with the group name (`mail.`) and are unique across the firmware.
- `nvs_key` is at most 15 characters. Never change it once released: it's where the
  stored value lives.
- A key that is renamed keeps working through `.alias = "old.key"` (console and DESK.CFG).
- `SETTING_SECRET` masks the value in listings and on the sheet; `SETTING_HIDDEN` keeps it
  off the generated sheet (console and DESK.CFG only).
- React to changes with `settings_add_listener("mail.", cb, NULL)`, for example to fetch
  again.

**The settings page.** Point `.settings` at a `ui_settings_page_t` to get a card on the
Settings screen. By default its sheet is generated from the group: a text field per
visible text setting, a - / + stepper per number, choice or on/off, and Save. Optional
fields add a summary and status line on the card, a check of the values before saving,
an "Import from SD card" button and a clear button such as "Remove account" (see
`mail_settings.c` and `spotify_settings.c`). With `.draw_choice` a choice setting shows
as a row of pictures instead of a stepper (the analogue clock's dial styles). A widget that needs a sheet of its own, like
the world clock's city wheels, sets `.open` and builds it with `ui_sheet_create()` and
`ui_sheet_open()`. A core service registers a card of its own with
`UI_SETTINGS_PAGE_REGISTER(name, page)` (see `components/location`).

### Console commands

Register them with `esp_console_cmd_register()` from the `console` callback. Name the
command after the widget (`mail`, `weather`, ...) and use subcommands, so widgets don't
clash.

### Screenshots

`preview.c` is compiled only by the simulator. It registers a function that sets mock
settings and publishes mock data, so the screenshots show a filled card:

```c
static void preview(const char *widget, ui_preview_step_t step)
{
    if (step == UI_PREVIEW_DATA) {
        settings_set_value("mail.user", "anna.svensson@gmail.com");
        mail_preview_set(&mock);         /* the service's data, then the card push */
    }
    /* UI_PREVIEW_SHEET: the widget's settings sheet was just opened; fill it in. */
}
UI_PREVIEW_REGISTER("mail", preview)
```

The shots keep settings in memory only, so mock values never reach a real NVS file.
Render them with `cmake --build build --target shots` and look at `tools/simulator/shots/`.

If the widget needs hardware or ESP-IDF parts the simulator has no stand-in for, put an
empty file named `DEVICE_ONLY` in the folder; the simulator then leaves it out.

To keep the widget in the simulator and still have device-only code, split it. The simulator
compiles only the `*.c` files directly in the widget folder, so put the device code in a
`device/` subfolder (the firmware's `CMakeLists.txt` lists it) and add a stand-in file next to
the others, for example `*_sim.c`, which the firmware doesn't list. `meeting/` does this: the
card and the protocol are shared, `device/meeting_ble.c` is the NimBLE server, and
`meeting_ble_sim.c` reports "Not in the simulator".

## Adding a widget

1. Create `widgets/<name>/` (or clone the widget's repo there) with a `Kconfig`, a
   `CMakeLists.txt` and the sources, as above.
2. Build. The new switch takes its default (on) the first time the build sees it.
3. Run `cmake --build build --target shots` and check the card on the pages, its settings card
   and its sheet.

The widget then shows up in Settings > Dashboard. If it fits next to the others it goes
on the last page; otherwise it gets a new page.

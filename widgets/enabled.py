#!/usr/bin/env python3
"""Print the widget folders that are switched on, for the PC simulator (tools/simulator).

    enabled.py [--sim] <sdkconfig>...

A widget is a folder here with a Kconfig that defines CONFIG_DESK_WIDGET_<FOLDER>. The
last config file that mentions the option decides ("=y" on, "is not set"/"=n" off); with
no mention the option's own default in the Kconfig applies. This matches what the
ESP-IDF build compiles.

--sim leaves out widgets marked device-only (a file named DEVICE_ONLY in the folder),
for code that needs hardware or ESP-IDF parts the simulator has no stand-in for.
"""
import pathlib
import re
import sys

args = sys.argv[1:]
sim = "--sim" in args
configs = [a for a in args if a != "--sim"]
here = pathlib.Path(__file__).resolve().parent


def kconfig_default(text, name):
    """The 'default y/n' inside the 'config NAME' (or 'menuconfig NAME') entry."""
    m = re.search(r"^\s*(?:menu)?config\s+%s\s*$(.*?)(?=^\s*(?:menu)?config\s|^\s*(?:if|endif|menu|endmenu)\b|\Z)"
                  % re.escape(name), text, re.M | re.S)
    return bool(m and re.search(r"^\s*default\s+y\b", m.group(1), re.M))


on = []
for kconfig in sorted(here.glob("*/Kconfig")):
    folder = kconfig.parent.name
    name = "DESK_WIDGET_" + folder.upper()
    sym = "CONFIG_" + name
    state = kconfig_default(kconfig.read_text(), name)
    for cfg in configs:
        try:
            text = pathlib.Path(cfg).read_text()
        except OSError:
            continue
        for line in text.splitlines():
            line = line.strip()
            if line.startswith(sym + "="):
                state = line == sym + "=y"
            elif line == "# " + sym + " is not set":
                state = False
    if state and not (sim and (kconfig.parent / "DEVICE_ONLY").exists()):
        on.append(folder)
print(" ".join(on))

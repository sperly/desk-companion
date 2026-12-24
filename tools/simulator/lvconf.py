#!/usr/bin/env python3
"""Generate an lv_conf.h for the PC preview from LVGL's own template."""
import re
import sys

src, dst = sys.argv[1], sys.argv[2]
sdl = len(sys.argv) > 3 and sys.argv[3] == 'sdl'     # the simulator's window driver
text = open(src).read()

# Enable the file's content.
text = re.sub(r'#if 0 /\* Set this to "1" to enable content \*/', '#if 1', text, count=1)

overrides = {
    'LV_USE_STDLIB_MALLOC': 'LV_STDLIB_CLIB',
    'LV_USE_STDLIB_STRING': 'LV_STDLIB_CLIB',
    'LV_USE_STDLIB_SPRINTF': 'LV_STDLIB_CLIB',
    'LV_USE_OS': 'LV_OS_NONE',
    'LV_USE_LOG': '0',
    'LV_USE_TINY_TTF': '1',
    'LV_TINY_TTF_FILE_SUPPORT': '0',
    'LV_USE_FLOAT': '1',
    'LV_DRAW_SW_DRAW_UNIT_CNT': '1',
    'LV_USE_SNAPSHOT': '1',           # page slides (ui.c)
}
if sdl:
    overrides['LV_USE_SDL'] = '1'
for key, val in overrides.items():
    text, n = re.subn(r'(#define\s+%s\s+)\S+' % key, r'\g<1>%s' % val, text, count=1)
    if n == 0:
        print('warning: %s not found in template' % key, file=sys.stderr)

# The template has no LV_COLOR_DEPTH entry; define it right after the include guard.
text = text.replace('#define LV_CONF_H\n', '#define LV_CONF_H\n\n#define LV_COLOR_DEPTH 32\n', 1)

open(dst, 'w').write(text)

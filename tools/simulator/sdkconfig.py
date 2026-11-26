#!/usr/bin/env python3
"""Turn the ESP-IDF sdkconfig into a C header (the simulator reads the same defaults as the firmware)."""
import re
import sys

src, dst = sys.argv[1], sys.argv[2]
out = ["#pragma once", "/* Generated from sdkconfig by sdkconfig.py. Do not edit. */"]
for line in open(src):
    m = re.match(r'^(CONFIG_[A-Z0-9_]+)=(.*)$', line.strip())
    if not m:
        continue
    name, value = m.groups()
    if value == 'y':
        value = '1'
    elif value == 'n':
        value = '0'
    out.append('#define %s %s' % (name, value))
open(dst, 'w').write('\n'.join(out) + '\n')

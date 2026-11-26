# FatFs (simulator only)

ChaN's FatFs R0.13 (http://elm-chan.org/fsw/ff/), used by the PC simulator to mount a
FAT disk image as the uSD card. ESP-IDF uses FatFs on the device too, so name rules
(8.3 vs long names) and error codes match.

Unmodified except `ffconf.h`: code page 437 and long names on only when the firmware's
sdkconfig enables `CONFIG_FATFS_LFN_HEAP` or `CONFIG_FATFS_LFN_STACK`.
License: see the header of `ff.c` (BSD-style, keep the notice).

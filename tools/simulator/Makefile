# PC simulator: the real UI and data modules running in an SDL window.
#
#   make -C tools/simulator        build build/simulator
#   make -C tools/simulator run    build and start it (needs a desktop session)
#   make -C tools/simulator sdimage                create build/sd.img, an empty FAT32 "uSD card"
#   make -C tools/simulator run SD=build/sd.img    start with that image as the uSD card
#   make -C tools/simulator shots                  render every screen of every theme to shots/
#                                                  (offscreen, mock data; needs ImageMagick)
#   SIM_SHOTS_RGB565=160 make -C tools/simulator shots   the same drawn as on the device:
#                                                  RGB565 in strips of 160 rows
#
# The image is a raw FAT volume or a whole-card dump (dd of a real card works too); a
# relative SD path is relative to tools/simulator. Edit it with mtools while the
# simulator is not running, e.g.  mcopy -i build/sd.img DESK.CFG ::   and   mdir -i build/sd.img ::
#
# Needs: gcc, make, python3, pkg-config, SDL2, libcurl, libcjson, OpenSSL (sdimage: dosfstools).
# The window shows the device layout (1920 x 480). Weather, news and mail use the
# internet, so mail needs the Gmail address and app password set in settings.

ROOT  := $(abspath ../..)
COMP  := $(ROOT)/components
LVGL  := $(ROOT)/vendor/lvgl
SIM   := $(abspath .)
BUILD := $(SIM)/build
FATFS := $(SIM)/third_party/fatfs
SD_MB ?= 128
PKGS  := sdl2 libcurl libcjson openssl libjpeg

INCS  := -I$(BUILD) -I$(SIM)/include -I$(LVGL) -I$(LVGL)/include -I$(LVGL)/src \
         -I$(COMP)/settings/include -I$(COMP)/net/include -I$(COMP)/sdcard/include -I$(COMP)/webclient/include \
         -I$(COMP)/board/include -I$(COMP)/audio/include -I$(COMP)/location/include -I$(COMP)/ui/include -I$(COMP)/ui -I$(ROOT)/main
CFLAGS := -O1 -g -std=gnu11 -Wall -Wno-unused-parameter -Wno-missing-field-initializers -Wno-deprecated-declarations \
          -D_GNU_SOURCE -DLV_CONF_INCLUDE_SIMPLE $(INCS) $(shell pkg-config --cflags $(PKGS)) \
          -MMD -MP                     # .d files: objects rebuild when a header they use changes
LVCFLAGS := -O1 -std=gnu11 -w -D_GNU_SOURCE -DLV_CONF_INCLUDE_SIMPLE $(INCS) $(shell pkg-config --cflags $(PKGS))
LDLIBS := $(shell pkg-config --libs $(PKGS)) -lm -lpthread

# Widgets: the ones switched on in the sdkconfig files (CONFIG_DESK_WIDGET_*), as in the
# firmware, minus those marked DEVICE_ONLY. Every .c file of the folder is built, including
# its preview.c (mock data for the shots), which the firmware leaves out.
WIDGETS := $(shell python3 $(ROOT)/widgets/enabled.py --sim $(addprefix $(ROOT)/,sdkconfig.defaults sdkconfig))
WIDGET_SRC := $(foreach w,$(WIDGETS),$(wildcard $(ROOT)/widgets/$(w)/*.c))

SHIM  := $(wildcard $(SIM)/src/*.c)
REAL  := $(COMP)/settings/settings.c $(COMP)/net/net_settings.c $(COMP)/audio/sounds.c \
         $(wildcard $(COMP)/location/*.c) \
         $(wildcard $(COMP)/ui/*.c) $(ROOT)/main/ui_bridge.c $(ROOT)/main/core_settings.c \
         $(ROOT)/main/sd_config.c $(ROOT)/main/backgrounds.c $(WIDGET_SRC)
LVSRC := $(shell find $(LVGL)/src -name '*.c' -not -path '*/drivers/*' -not -path '*/test/*') \
         $(wildcard $(LVGL)/src/drivers/sdl/*.c)

FONTDIR := $(COMP)/ui/fonts
FONTS := $(wildcard $(FONTDIR)/*.ttf)

OBJS  := $(patsubst $(SIM)/src/%.c,$(BUILD)/sim/%.o,$(SHIM)) \
         $(patsubst $(ROOT)/%.c,$(BUILD)/obj/%.o,$(REAL)) \
         $(patsubst $(LVGL)/%.c,$(BUILD)/lvgl/%.o,$(LVSRC)) \
         $(patsubst $(FATFS)/%.c,$(BUILD)/fatfs/%.o,$(FATFS)/ff.c $(FATFS)/ffunicode.c) \
         $(BUILD)/fonts.o

# Firmware code that uses /sdcard runs against the FAT image through the VFS shim.
$(BUILD)/obj/widgets/spotify/art_cache.o $(BUILD)/obj/main/sd_config.o $(BUILD)/obj/main/backgrounds.o: CFLAGS += -include $(SIM)/include/sim_vfs.h
$(BUILD)/sim/sdcard_sim.o: CFLAGS += -I$(FATFS)

# The firmware embeds the fonts with EMBED_FILES; here they are linked as binary blobs
# under the same _binary_<name>_ttf_start/_end symbols.
$(BUILD)/fonts.o: $(FONTS)
	@mkdir -p $(dir $@)
	cd $(FONTDIR) && ld -r -b binary -o $@ $(notdir $(FONTS))

.DEFAULT_GOAL := all

all: $(BUILD)/simulator

$(BUILD)/simulator: $(OBJS)
	$(CC) $(OBJS) -o $@ $(LDLIBS)

# sdkconfig overrides sdkconfig.defaults, as in idf.py. Either may be missing.
SDKCONFIGS := $(wildcard $(ROOT)/sdkconfig.defaults $(ROOT)/sdkconfig)

$(BUILD)/sdkconfig.h: $(SDKCONFIGS) $(SIM)/sdkconfig.py
	@mkdir -p $(dir $@)
	python3 $(SIM)/sdkconfig.py $@ $(SDKCONFIGS)

$(BUILD)/lv_conf.h: $(LVGL)/lv_conf_template.h $(SIM)/lvconf.py
	@mkdir -p $(dir $@)
	python3 $(SIM)/lvconf.py $< $@ sdl

$(BUILD)/sim/%.o: $(SIM)/src/%.c $(BUILD)/lv_conf.h $(BUILD)/sdkconfig.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/obj/%.o: $(ROOT)/%.c $(BUILD)/lv_conf.h $(BUILD)/sdkconfig.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/fatfs/%.o: $(FATFS)/%.c $(FATFS)/ffconf.h $(BUILD)/sdkconfig.h
	@mkdir -p $(dir $@)
	$(CC) -O1 -g -w -I$(FATFS) -I$(BUILD) -c $< -o $@

$(BUILD)/lvgl/%.o: $(LVGL)/%.c $(BUILD)/lv_conf.h
	@mkdir -p $(dir $@)
	$(CC) $(LVCFLAGS) -c $< -o $@

run: all
	cd $(SIM) && ./build/simulator $(if $(SD),--sd '$(SD)')

# Screenshots of every theme: pages, settings, each widget's sheet, the widgets sheet and a
# drag. THEME=<name> renders one theme only.
shots: all
	cd $(SIM) && rm -f shots/*.png && ./build/simulator --shots shots $(THEME)

# An empty FAT32 card image (sparse file). Will not overwrite an existing image.
sdimage: $(BUILD)/sd.img
$(BUILD)/sd.img:
	@mkdir -p $(dir $@)
	mkfs.fat -C -F 32 -n DESKSD $@ $$(( $(SD_MB) * 1024 ))

clean:
	rm -rf $(BUILD)

.PHONY: all run shots sdimage clean

-include $(OBJS:.o=.d)

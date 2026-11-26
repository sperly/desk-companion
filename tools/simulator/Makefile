# PC simulator: the real UI and data modules running in an SDL window.
#
#   make -C tools/simulator        build build/simulator
#   make -C tools/simulator run    build and start it (needs a desktop session)
#
# Needs: gcc, make, python3, pkg-config, SDL2, libcurl, libcjson, OpenSSL.
# The window shows the device layout (1920 x 480). Weather, news and mail use the
# internet, so mail needs the Gmail address and app password set in settings.

ROOT  := $(abspath ../..)
COMP  := $(ROOT)/components
LVGL  := $(ROOT)/managed_components/lvgl__lvgl
SIM   := $(abspath .)
BUILD := $(SIM)/build
PKGS  := sdl2 libcurl libcjson openssl libjpeg

INCS  := -I$(BUILD) -I$(SIM)/include -I$(LVGL) -I$(LVGL)/include -I$(LVGL)/src \
         -I$(COMP)/settings/include -I$(COMP)/net/include -I$(COMP)/weather/include \
         -I$(COMP)/news/include -I$(COMP)/mail/include -I$(COMP)/spotify/include -I$(COMP)/sdcard/include -I$(COMP)/webclient/include \
         -I$(COMP)/board/include -I$(COMP)/audio/include -I$(COMP)/desk_events/include \
         -I$(COMP)/ui/include -I$(COMP)/ui -I$(ROOT)/main
CFLAGS := -O1 -g -std=gnu11 -Wall -Wno-unused-parameter -Wno-missing-field-initializers -Wno-deprecated-declarations \
          -D_GNU_SOURCE -DLV_CONF_INCLUDE_SIMPLE $(INCS) $(shell pkg-config --cflags $(PKGS))
LVCFLAGS := -O1 -std=gnu11 -w -D_GNU_SOURCE -DLV_CONF_INCLUDE_SIMPLE $(INCS) $(shell pkg-config --cflags $(PKGS))
LDLIBS := $(shell pkg-config --libs $(PKGS)) -lm -lpthread

SHIM  := $(wildcard $(SIM)/src/*.c)
REAL  := $(COMP)/settings/settings.c $(COMP)/weather/weather.c $(COMP)/weather/weather_text.c \
         $(COMP)/news/news.c $(COMP)/mail/mail.c $(COMP)/desk_events/desk_events.c \
         $(COMP)/spotify/spotify.c $(wildcard $(COMP)/ui/*.c) $(ROOT)/main/ui_bridge.c
LVSRC := $(shell find $(LVGL)/src -name '*.c' -not -path '*/drivers/*' -not -path '*/test/*') \
         $(wildcard $(LVGL)/src/drivers/sdl/*.c)

FONTDIR := $(COMP)/ui/fonts
FONTS := $(wildcard $(FONTDIR)/*.ttf)

OBJS  := $(patsubst $(SIM)/src/%.c,$(BUILD)/sim/%.o,$(SHIM)) \
         $(patsubst $(ROOT)/%.c,$(BUILD)/obj/%.o,$(REAL)) \
         $(patsubst $(LVGL)/%.c,$(BUILD)/lvgl/%.o,$(LVSRC)) \
         $(BUILD)/fonts.o

# The firmware embeds the fonts with EMBED_FILES; here they are linked as binary blobs
# under the same _binary_<name>_ttf_start/_end symbols.
$(BUILD)/fonts.o: $(FONTS)
	@mkdir -p $(dir $@)
	cd $(FONTDIR) && ld -r -b binary -o $@ $(notdir $(FONTS))

.DEFAULT_GOAL := all

all: $(BUILD)/simulator

$(BUILD)/simulator: $(OBJS)
	$(CC) $(OBJS) -o $@ $(LDLIBS)

$(BUILD)/sdkconfig.h: $(ROOT)/sdkconfig $(SIM)/sdkconfig.py
	@mkdir -p $(dir $@)
	python3 $(SIM)/sdkconfig.py $< $@

$(BUILD)/lv_conf.h: $(LVGL)/lv_conf_template.h ../preview/conf.py
	@mkdir -p $(dir $@)
	python3 ../preview/conf.py $< $@ sdl

$(BUILD)/sim/%.o: $(SIM)/src/%.c $(BUILD)/lv_conf.h $(BUILD)/sdkconfig.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/obj/%.o: $(ROOT)/%.c $(BUILD)/lv_conf.h $(BUILD)/sdkconfig.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/lvgl/%.o: $(LVGL)/%.c $(BUILD)/lv_conf.h
	@mkdir -p $(dir $@)
	$(CC) $(LVCFLAGS) -c $< -o $@

run: all
	cd $(SIM) && ./build/simulator

clean:
	rm -rf $(BUILD)

.PHONY: all run clean

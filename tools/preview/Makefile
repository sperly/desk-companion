# PC design preview of the DeskCompanion UI (renders screenshots, no hardware needed).
#
#   make -C tools/preview            build
#   make -C tools/preview shots      render all themes and pages into tools/preview/out/
#
# Needs: gcc, make, ImageMagick (convert). LVGL comes from the ESP-IDF managed component.

ROOT      := $(abspath ../..)
LVGL      := $(ROOT)/managed_components/lvgl__lvgl
UI        := $(ROOT)/components/ui
BUILD     := $(abspath build)
FONTS     := sans-light sans-regular sans-bold mono-regular mono-bold serif-regular serif-bold icons-ui icons-weather

CFLAGS    := -O2 -std=gnu11 -w -DLV_CONF_INCLUDE_SIMPLE -I$(BUILD) -I$(LVGL) -I$(LVGL)/src \
             -I$(UI) -I$(UI)/include -Istubs \
             -I$(ROOT)/components/weather/include -I$(ROOT)/components/news/include \
             -I$(ROOT)/components/mail/include

LVGL_SRC  := $(shell find $(LVGL)/src -name '*.c' -not -path '*/drivers/*' -not -path '*/test/*')
LVGL_OBJ  := $(patsubst $(LVGL)/%.c,$(BUILD)/lvgl/%.o,$(LVGL_SRC))
UI_SRC    := $(wildcard $(UI)/*.c) $(ROOT)/components/weather/weather_text.c
UI_OBJ    := $(patsubst $(ROOT)/%.c,$(BUILD)/app/%.o,$(UI_SRC))
FONT_OBJ  := $(patsubst %,$(BUILD)/fonts/%.o,$(FONTS))

all: $(BUILD)/preview

$(BUILD)/lv_conf.h: $(LVGL)/lv_conf_template.h conf.py
	@mkdir -p $(BUILD)
	python3 conf.py $< $@

$(BUILD)/lvgl/%.o: $(LVGL)/%.c $(BUILD)/lv_conf.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/app/%.o: $(ROOT)/%.c $(BUILD)/lv_conf.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/main.o: main.c $(BUILD)/lv_conf.h
	$(CC) $(CFLAGS) -c $< -o $@

# Embed the TTF files exactly like ESP-IDF's EMBED_FILES does (same symbol names).
$(BUILD)/fonts/%.o: $(UI)/fonts/%.ttf
	@mkdir -p $(dir $@)
	cd $(UI)/fonts && ld -r -b binary -o $@ $(notdir $<)

$(BUILD)/preview: $(BUILD)/main.o $(UI_OBJ) $(LVGL_OBJ) $(FONT_OBJ)
	$(CC) $^ -o $@ -lm

shots: all
	@mkdir -p out
	$(BUILD)/preview out

clean:
	rm -rf $(BUILD) out

.PHONY: all shots clean

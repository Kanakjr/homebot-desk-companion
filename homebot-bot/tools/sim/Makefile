# Desktop preview of the UI (macOS/Linux, clang). Run from homebot-bot/: make -C tools/sim OUT=/some/dir
ROOT := ../..
OUT  ?= /tmp/homebot-sim
INC  := -Istubs -I$(ROOT)/libraries/ArduinoJson/src -I$(OUT) -I$(ROOT)/libraries -I$(ROOT)/libraries/lvgl -I$(ROOT)/src -DLV_CONF_INCLUDE_SIMPLE
LV_SRC := $(shell find $(ROOT)/libraries/lvgl/src -name '*.c')
LV_OBJ := $(patsubst $(ROOT)/libraries/lvgl/src/%.c,$(OUT)/lv/%.o,$(LV_SRC))
FONT_SRC := $(wildcard $(ROOT)/src/fonts/*.c)
FONT_OBJ := $(patsubst $(ROOT)/src/fonts/%.c,$(OUT)/fonts/%.o,$(FONT_SRC))

.PHONY: run live ux
.DEFAULT_GOAL := run
# Live emulator binary (tools/sim/live.py builds and runs it).
live: $(OUT)/sim_live

# UX test pass on a private offline emulator: screenshots + checks -> ../../build/ux, exit 1 on a critical.
ux:
	python3 ux_run.py --spawn --out ../../build/ux

UI_SRC := $(ROOT)/src/ui.cpp $(ROOT)/src/face.cpp $(ROOT)/src/fast_ring.cpp $(ROOT)/src/cat.cpp $(ROOT)/src/movie.cpp $(ROOT)/src/chonk_popin.cpp $(ROOT)/src/voice_face.cpp $(ROOT)/src/avatar_profiles.cpp $(ROOT)/src/watch_screens.cpp $(ROOT)/src/hold_confirm.cpp $(ROOT)/src/metered.cpp $(ROOT)/src/flick.cpp $(ROOT)/src/settings.cpp $(ROOT)/src/demo.cpp $(ROOT)/src/setup_screen.cpp

$(OUT)/sim_live: sim_live.cpp $(UI_SRC) $(ROOT)/src/companion_proto.cpp $(wildcard $(ROOT)/src/*.h) $(LV_OBJ) $(FONT_OBJ)
	clang++ -std=c++17 -O1 -g -w $(INC) sim_live.cpp $(UI_SRC) $(ROOT)/src/companion_proto.cpp $(FONT_OBJ) $(LV_OBJ) -o $@

run: $(OUT)/sim
	cd $(OUT) && ./sim && python3 -I $(CURDIR)/render.py $(OUT)

# Same lv_conf as the firmware, minus the byte swap the SPI panel needs.
$(OUT)/lv_conf.h: $(ROOT)/lv_conf.h
	@mkdir -p $(OUT)
	sed -e 's/#define LV_COLOR_16_SWAP 1/#define LV_COLOR_16_SWAP 0/' $< > $@

$(OUT)/lv/%.o: $(ROOT)/libraries/lvgl/src/%.c $(OUT)/lv_conf.h
	@mkdir -p $(dir $@)
	@clang -c -O1 -w $(INC) $< -o $@

$(OUT)/fonts/%.o: $(ROOT)/src/fonts/%.c $(OUT)/lv_conf.h
	@mkdir -p $(dir $@)
	@clang -c -O1 -w $(INC) $< -o $@

$(OUT)/sim: sim.cpp $(ROOT)/src/ui.cpp $(ROOT)/src/ui.h $(ROOT)/src/face.cpp $(ROOT)/src/face.h $(ROOT)/src/fast_ring.cpp $(ROOT)/src/cat.cpp $(ROOT)/src/cat_pack.h $(ROOT)/src/movie.cpp $(ROOT)/src/chonk_popin.cpp $(ROOT)/src/chonk_popin.h $(ROOT)/src/voice_face.cpp $(ROOT)/src/voice_face.h $(ROOT)/src/chonk_cat_stencils.h $(ROOT)/src/avatar_profiles.cpp $(ROOT)/src/avatar_profiles.h $(ROOT)/src/watch_screens.cpp $(ROOT)/src/watch_screens.h $(ROOT)/src/hold_confirm.cpp $(ROOT)/src/metered.cpp $(ROOT)/src/flick.cpp $(ROOT)/src/settings.cpp $(ROOT)/src/demo.cpp $(ROOT)/src/setup_screen.cpp $(ROOT)/src/hold_confirm.h $(ROOT)/src/tile_types.h $(ROOT)/src/pixel_ui.h $(ROOT)/src/ctx_types.h $(ROOT)/src/fast_ring.h $(ROOT)/src/cat.h $(ROOT)/src/movie.h $(LV_OBJ) $(FONT_OBJ)
	clang++ -std=c++17 -O1 -w $(INC) sim.cpp $(ROOT)/src/ui.cpp $(ROOT)/src/face.cpp $(ROOT)/src/fast_ring.cpp $(ROOT)/src/cat.cpp $(ROOT)/src/movie.cpp $(ROOT)/src/chonk_popin.cpp $(ROOT)/src/voice_face.cpp $(ROOT)/src/avatar_profiles.cpp $(ROOT)/src/watch_screens.cpp $(ROOT)/src/hold_confirm.cpp $(ROOT)/src/metered.cpp $(ROOT)/src/flick.cpp $(ROOT)/src/settings.cpp $(ROOT)/src/demo.cpp $(ROOT)/src/setup_screen.cpp $(FONT_OBJ) $(LV_OBJ) -o $@

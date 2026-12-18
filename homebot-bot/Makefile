# HomeBot Bot firmware - build/flash helpers. Usage: make help
SKETCH := .
PORT   ?= $(firstword $(wildcard /dev/cu.usbmodem*))
# Same board options as amoled-1.43 (verified on this board): 16MB flash, OPI PSRAM, USB-CDC on boot
FQBN   ?= esp32:esp32:esp32s3:CDCOnBoot=cdc,FlashSize=16M,PSRAM=opi,PartitionScheme=app3M_fat9M_16MB
CLI    := arduino-cli
HOMEBOT_ENV ?= $(HOME)/HomeServer/Apps/homebot/.env

.PHONY: help deps secrets build flash monitor run clean check-port cat

help:
	@echo "make deps      install LVGL 8.4.0 + ArduinoJson into ./libraries (once)"
	@echo "make secrets   create secrets.h from the template, API key filled from HomeBot's .env"
	@echo "make build     compile"
	@echo "make flash     compile + upload (PORT=$(PORT))"
	@echo "make monitor   serial monitor at 115200"
	@echo "make run       flash then monitor"
	@echo "make cat       regenerate the cat sprite pack (src/cat_pack.h) and preview PNGs in build/cat"

deps:
	ARDUINO_DIRECTORIES_USER=$(CURDIR) $(CLI) lib install "lvgl@8.4.0" "ArduinoJson@7.4.2"

# LVGL looks for lv_conf.h next to its own folder.
libraries/lv_conf.h: lv_conf.h
	@test -d libraries/lvgl || { echo "Run 'make deps' first"; exit 1; }
	cp lv_conf.h libraries/lv_conf.h

# Never overwrites an existing secrets.h and never prints secret values.
secrets:
	@if [ -f secrets.h ]; then HOMEBOT_ENV="$(HOMEBOT_ENV)" python3 scripts/fill_secrets.py secrets.h; \
	  echo "secrets.h exists: only filled missing values"; exit 0; fi; \
	cp secrets.example.h secrets.h; chmod 600 secrets.h; \
	HOMEBOT_ENV="$(HOMEBOT_ENV)" python3 scripts/fill_secrets.py secrets.h; \
	echo "Now edit secrets.h and set your Wi-Fi networks in WIFI_NETWORKS (2.4 GHz network)."

# BENCH=1 builds a self-driving page-swipe benchmark (serial log) instead of the normal perf log.
# TOUCHLOG=1 logs every raw touch-panel read (and I2C errors) to serial, to chase phantom touches.
# -O2 instead of the core's -Os: LVGL's software renderer is the hot path (flash use +~10%).
BUILD_PROPS := --build-property "compiler.optimization_flags=-O2" \
               $(if $(BENCH)$(TOUCHLOG),--build-property "compiler.cpp.extra_flags=$(if $(BENCH),-DHB_BENCH=1) $(if $(TOUCHLOG),-DHB_TOUCH_LOG=1)")

# The cat sprite packs (Pumpkin) are rendered from SVG by tools/cat/make_cat.py with resvg; uv fetches the deps.
src/cat_pack.h: tools/cat/make_cat.py
	uv run -q --with resvg-py --with pillow --with numpy python tools/cat/make_cat.py --out build/cat

cat: src/cat_pack.h

build: libraries/lv_conf.h src/cat_pack.h
	$(CLI) compile --fqbn "$(FQBN)" --libraries libraries --build-path build $(BUILD_PROPS) $(SKETCH)

check-port:
	@test -n "$(PORT)" || { echo "No /dev/cu.usbmodem* port. Plug the board in or pass PORT=..."; exit 1; }

flash: build check-port
	$(CLI) upload --fqbn "$(FQBN)" --port $(PORT) --input-dir build $(SKETCH)

monitor: check-port
	$(CLI) monitor --port $(PORT) --config baudrate=115200

run: flash monitor

clean:
	rm -rf ./build

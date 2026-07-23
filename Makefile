APP_ID  := bt_spy
APP_DIR := $(CURDIR)/bt_spy
FAP_OUT := $(CURDIR)/$(APP_ID).fap
SD_CARD_FLIP := D:

# ufbt places the built FAP in one of these locations depending on version/config:
#   FAP_A — classic dist/ output (older ufbt)
#   FAP_B — app-local .ufbt/ (some configurations)
#   FAP_C — global UFBT_HOME/build/ (current ufbt 0.2.x default)
FAP_A   := $(APP_DIR)/dist/$(APP_ID).fap
FAP_B   := $(APP_DIR)/.ufbt/build/$(APP_ID).fap
FAP_C    = $(UFBT_HOME)/build/$(APP_ID).fap

# ── Fix: ufbt + GCC on Windows need UFBT_HOME and TEMP set correctly.
#
# Problem 1 – UFBT_HOME: MSYS2 overrides USERPROFILE and HOME to
#   C:\msys64\home\... so ufbt finds the SDK in the wrong place.
# Problem 2 – TEMP/TMP: GCC (arm-none-eabi-gcc.exe, a Windows binary)
#   creates temp files via Win32 GetTempPath(), which reads TEMP then TMP.
#   MSYS2 does not export Windows-style TEMP/TMP, so GCC falls back to
#   C:\WINDOWS\ which is read-only, causing "Cannot create temporary file".
#
# Fix: use [System.Environment]::GetFolderPath() which reads the registry
# (not the inherited environment) and always returns the correct Windows paths.
_WIN_HOME   := $(shell powershell.exe -NoProfile -NonInteractive -Command '[System.Environment]::GetFolderPath("UserProfile")' 2>/dev/null | tr -d '\r\n')
_WIN_TEMP   := $(shell powershell.exe -NoProfile -NonInteractive -Command '[System.Environment]::GetFolderPath("LocalApplicationData")' 2>/dev/null | tr -d '\r\n')\Temp
export UFBT_HOME := $(shell printf '%s' '$(_WIN_HOME)' | tr '\\' '/')/.ufbt
export TEMP      := $(_WIN_TEMP)
export TMP       := $(_WIN_TEMP)

UFBT := poetry run ufbt

# ─── MAC vendor (OUI) lookup database ──────────────────────────────────────────
# bt_spy resolves unnamed BLE devices' vendor from their MAC OUI at save time
# (bt_spy/mac_vendor.c) against a CSV on the SD card. Generated from the
# mac-address-vendor-database submodule's IEEE MA-L export; see
# scripts/gen_oui_csv.py for the format/rationale.
PYTHON  ?= python3
OUI_SRC := $(CURDIR)/mac-address-vendor-database/data/raw/ma-l.csv
OUI_OUT := $(CURDIR)/build/oui.csv

# ─── ESP32 Marauder firmware (Flipper WiFi dev board) ──────────────────────────
# The bt_spy app drives a modified Marauder over UART (the "sharktooth" bridge)
# to reach a SharkOS device over WiFi. These targets build/flash that Marauder
# firmware onto the WiFi dev board.
#
# Marauder only builds against ESP32 Arduino core 2.0.x, while SharkOS uses 3.x.
# To avoid clobbering a globally-installed core, we keep an ISOLATED arduino-cli
# data directory just for Marauder (.marauder-arduino/).
MARAUDER_ROOT   := $(CURDIR)/ESP32Marauder
MARAUDER_SKETCH := $(MARAUDER_ROOT)/esp32_marauder
# ESP32 core 2.0.x on Windows blows past the ~32K command-line limit if tool +
# include paths are long, so keep this isolated dir at a SHORT home-root path.
MARAUDER_DATA   := $(shell printf '%s' '$(_WIN_HOME)' | tr '\\' '/')/.st_mrdr
ARDUINO_CLI     ?= arduino-cli
# Marauder CI pins core 2.0.11 for the Flipper board; 2.0.x is required.
MARAUDER_CORE   ?= esp32:esp32@2.0.11
# Official Flipper Zero WiFi Dev Board is ESP32-S2-WROVER (HAS PSRAM). These
# menu options mirror the upstream Marauder CI build exactly — in particular
# PSRAM=enabled is REQUIRED or the board boot-loops (no LED). Override for other
# boards, e.g. make flash-marauder PORT=COM7 MARAUDER_FQBN=esp32:esp32:esp32
MARAUDER_FQBN   ?= esp32:esp32:esp32s2:PartitionScheme=min_spiffs,FlashSize=4M,PSRAM=enabled
ESP32_INDEX     := https://raw.githubusercontent.com/espressif/arduino-esp32/gh-pages/package_esp32_index.json
# Extra index libraries Marauder needs (bundled ones live in the repo submodules).
MARAUDER_LIBS   ?= MicroNMEA EspSoftwareSerial AsyncTCP
# Serial port of the WiFi dev board (required for flashing), e.g. COM7 / /dev/ttyACM0
PORT            ?=

# arduino-cli pinned to the isolated data dir so it never sees the global core.
ACLI = ARDUINO_DIRECTORIES_DATA="$(MARAUDER_DATA)/data" \
       ARDUINO_DIRECTORIES_DOWNLOADS="$(MARAUDER_DATA)/downloads" \
       ARDUINO_DIRECTORIES_USER="$(MARAUDER_DATA)/user" \
       $(ARDUINO_CLI)

# Marauder intentionally overrides the ESP-IDF weak symbol
# ieee80211_raw_frame_sanity_check (for raw 802.11 injection); the core 2.0.x
# linker needs --allow-multiple-definition so Marauder's version wins.
MARAUDER_COMPILE = $(ACLI) compile --fqbn "$(MARAUDER_FQBN)" \
	--build-property "compiler.c.elf.extra_flags=-Wl,--allow-multiple-definition" \
	--libraries "$(MARAUDER_SKETCH)/libraries" \
	--libraries "$(MARAUDER_ROOT)/libraries"

# ─── Auto-install ──────────────────────────────────────────────────────────────
# .poetry.installed is touched after 'poetry install' succeeds.
# It is rebuilt only when pyproject.toml or poetry.lock changes.

.poetry.installed: pyproject.toml
	@command -v poetry >/dev/null 2>&1 || { \
		echo ""; \
		echo "  ERROR: poetry not found."; \
		echo "  Install it with:"; \
		echo "    curl -sSL https://install.python-poetry.org | python3 -"; \
		echo ""; \
		exit 1; \
	}
	poetry install --no-root
	@touch $@

# ─── Targets ───────────────────────────────────────────────────────────────────

.PHONY: all build clean cleanall launch help install oui-csv \
        marauder-deps build-marauder flash-marauder marauder-clean

.DEFAULT_GOAL := build

## build    : install ufbt via poetry (if needed), compile the FAP, copy to project root
build: .poetry.installed
	cd $(APP_DIR) && $(UFBT) build
	@fap=""; \
	if   [ -f "$(FAP_A)" ]; then fap="$(FAP_A)"; \
	elif [ -f "$(FAP_B)" ]; then fap="$(FAP_B)"; \
	elif [ -f "$(FAP_C)" ]; then fap="$(FAP_C)"; \
	else \
		echo "ERROR: FAP not found after build."; \
		exit 1; \
	fi; \
	cp -f "$$fap" "$(FAP_OUT)" && \
	echo "==> $(FAP_OUT)"

## launch   : build and run directly on a USB-connected Flipper
launch: .poetry.installed
	cd $(APP_DIR) && $(UFBT) launch

# oui.csv is regenerated whenever the submodule's source export or the
# generator script changes.
$(OUI_OUT): $(OUI_SRC) scripts/gen_oui_csv.py
	@if [ ! -f "$(OUI_SRC)" ]; then \
		echo "ERROR: $(OUI_SRC) not found."; \
		echo "  Run: git submodule update --init mac-address-vendor-database"; \
		exit 1; \
	fi
	@mkdir -p "$(CURDIR)/build"
	$(PYTHON) scripts/gen_oui_csv.py "$(OUI_SRC)" "$(OUI_OUT)"

## oui-csv  : (re)generate build/oui.csv, the on-device MAC-vendor lookup DB
oui-csv: $(OUI_OUT)

# ─── Install to Flipper SD card ────────────────────────────────────────────────
# SD_CARD_FLIP is the drive letter the Flipper's SD card is mounted at
# (defined at the top of this file). Override per-invocation if it differs:
#   make install SD_CARD_FLIP=E:
SD_APPS_DIR := $(SD_CARD_FLIP)/apps/Bluetooth
SD_DATA_DIR := $(SD_CARD_FLIP)/bt_spy

## install   : build the FAP + OUI vendor DB and copy both onto the Flipper's SD card
install: build $(OUI_OUT)
	@if [ ! -d "$(SD_CARD_FLIP)/" ]; then \
		echo "ERROR: $(SD_CARD_FLIP) not found -- is the Flipper's SD card mounted there?"; \
		echo "  Override with: make install SD_CARD_FLIP=E:"; \
		exit 1; \
	fi
	mkdir -p "$(SD_APPS_DIR)" "$(SD_DATA_DIR)"
	cp -f "$(FAP_OUT)" "$(SD_APPS_DIR)/$(APP_ID).fap"
	cp -f "$(OUI_OUT)" "$(SD_DATA_DIR)/oui.csv"
	@echo "==> $(SD_APPS_DIR)/$(APP_ID).fap"
	@echo "==> $(SD_DATA_DIR)/oui.csv"

# ─── Marauder firmware (WiFi dev board) ────────────────────────────────────────

# One-time bootstrap: install ESP32 core 2.0.x + index libs into the isolated dir.
.marauder-deps.installed:
	@command -v $(ARDUINO_CLI) >/dev/null 2>&1 || { \
		echo "ERROR: arduino-cli not found. Install from https://arduino.github.io/arduino-cli/"; \
		exit 1; \
	}
	$(ACLI) core update-index --additional-urls $(ESP32_INDEX)
	$(ACLI) core install "$(MARAUDER_CORE)" --additional-urls $(ESP32_INDEX)
	$(ACLI) lib install $(MARAUDER_LIBS)
	@touch $@

## marauder-deps  : install the isolated ESP32 core 2.0.x + libs for Marauder
marauder-deps: .marauder-deps.installed
	@echo "Marauder build deps ready in $(MARAUDER_DATA)"

## build-marauder : compile the Marauder firmware for the WiFi dev board
build-marauder: .marauder-deps.installed
	$(MARAUDER_COMPILE) "$(MARAUDER_SKETCH)"

## flash-marauder : compile + flash Marauder to the WiFi dev board (needs PORT=…)
flash-marauder: .marauder-deps.installed
	@if [ -z "$(PORT)" ]; then \
		echo "ERROR: set PORT, e.g. make flash-marauder PORT=COM7"; \
		echo "  (find it with: $(ARDUINO_CLI) board list)"; \
		exit 1; \
	fi
	$(MARAUDER_COMPILE) --upload -p "$(PORT)" "$(MARAUDER_SKETCH)"
	@echo "==> flashed Marauder ($(MARAUDER_FQBN)) to $(PORT)"

## marauder-clean : remove the isolated Marauder arduino-cli data dir
marauder-clean:
	rm -rf "$(MARAUDER_DATA)" .marauder-deps.installed

## clean    : remove FAP + oui.csv build artifacts (keeps poetry venv + ufbt SDK cache)
clean:
	@cd $(APP_DIR) && $(UFBT) clean 2>/dev/null || true
	rm -rf "$(APP_DIR)/dist/" "$(APP_DIR)/.ufbt/build/" "$(CURDIR)/build/"
	rm -f "$(FAP_OUT)"

## cleanall : remove build artifacts, poetry venv, and the ufbt SDK cache
cleanall: clean
	poetry env remove --all 2>/dev/null || true
	rm -f .poetry.installed

## help     : list available targets
help:
	@grep -E '^##' Makefile | sed 's/## /  /'

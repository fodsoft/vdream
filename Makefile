# SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
# SPDX-License-Identifier: GPL-3.0+

.DEFAULT_GOAL := help

CONFIG          ?= Release
JOBS            ?= $(shell nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 4)
GUI             ?=
QT_PREFIX       ?=
CMAKE_ARGS      ?=
V               ?=
ANDROID_ABI     ?= arm64-v8a
ANDROID_PLATFORM ?= android-24
ANDROID_ABIS    := arm64-v8a armeabi-v7a x86_64 x86

ROM             ?=
BIOS            ?=
CARD            ?=


ifeq ($(OS),Windows_NT)
  HOST          := windows
  EXE           := .exe
  NATIVE_TARGET := win-x64
  NATIVE_DIR    := build/windows-x64
else
  HOST          := $(shell uname -s | tr '[:upper:]' '[:lower:]')
  EXE           :=
  NATIVE_TARGET := linux
  NATIVE_DIR    := build/linux
endif

GENERATOR       := $(if $(shell command -v ninja 2>/dev/null),Ninja,Unix Makefiles)
VERBOSE_FLAG    := $(if $(V),--verbose,)

EXTRA_CONFIGURE := $(if $(GUI),-DVDREAM_BUILD_GUI=ON,) \
                   $(if $(QT_PREFIX),-DCMAKE_PREFIX_PATH=$(QT_PREFIX),) \
                   $(CMAKE_ARGS)

define require_windows
@[ "$(HOST)" = windows ] || { \
  echo "error: '$@' builds with Visual Studio, which only exists on Windows."; \
  echo "       From Linux/WSL cross-compile instead:  make mingw-x64   (or mingw-x86)"; \
  exit 1; }
endef

define require_tool
@command -v $(1) >/dev/null 2>&1 || { echo "error: '$(1)' not found. $(2)"; exit 1; }
endef

define require_var
@[ -n "$($(1))" ] || { echo "error: $(1) is required, e.g.  $(2)"; exit 1; }
endef

define vs_build
cmake --preset $(1) $(EXTRA_CONFIGURE)
cmake --build --preset $(1) --config $(CONFIG) --parallel $(JOBS) $(VERBOSE_FLAG)
@echo "==> build/$(1)/bin/"
endef

define cmake_build
cmake -S . -B $(1) -G "$(GENERATOR)" -DCMAKE_BUILD_TYPE=$(CONFIG) $(2) $(EXTRA_CONFIGURE)
cmake --build $(1) --parallel $(JOBS) $(VERBOSE_FLAG)
@echo "==> $(1)/bin/"
endef

ASAN_FLAGS := -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined
ASAN_ARGS  := -DCMAKE_BUILD_TYPE=Debug -DVDREAM_BUILD_GUI=OFF "-DCMAKE_C_FLAGS=$(ASAN_FLAGS)" \
              "-DCMAKE_EXE_LINKER_FLAGS=-fsanitize=address,undefined" \
              "-DCMAKE_SHARED_LINKER_FLAGS=-fsanitize=address,undefined"

define mingw_args
-DCMAKE_SYSTEM_NAME=Windows -DCMAKE_SYSTEM_PROCESSOR=$(2) \
-DCMAKE_C_COMPILER=$(1)-w64-mingw32-gcc -DCMAKE_RC_COMPILER=$(1)-w64-mingw32-windres \
-DCMAKE_FIND_ROOT_PATH=/usr/$(1)-w64-mingw32 \
-DCMAKE_FIND_ROOT_PATH_MODE_LIBRARY=ONLY -DCMAKE_FIND_ROOT_PATH_MODE_INCLUDE=ONLY \
-DCMAKE_FIND_ROOT_PATH_MODE_PACKAGE=ONLY -DVDREAM_BUILD_GUI=OFF
endef

define android_build
$(call cmake_build,build/android-$(1),-DCMAKE_TOOLCHAIN_FILE=$(ANDROID_NDK)/build/cmake/android.toolchain.cmake \
  -DANDROID_ABI=$(1) -DANDROID_PLATFORM=$(ANDROID_PLATFORM) \
  -DVDREAM_BUILD_GUI=OFF -DVDREAM_BUILD_TESTS=OFF)
endef


win-x64:
	$(call require_windows)
	$(call vs_build,windows-x64)

win-x86:
	$(call require_windows)
	$(call vs_build,windows-x86)

win-arm64:
	$(call require_windows)
	$(call vs_build,windows-arm64)

win-all: win-x64 win-x86 win-arm64 ## All three Windows builds

msys2:
	$(call require_tool,gcc,In MSYS2 run: make deps-msys2)
	$(call cmake_build,build/msys2,)

linux:
	$(call require_tool,ninja,Install ninja-build (make deps-ubuntu))
	cmake --preset linux -DCMAKE_BUILD_TYPE=$(CONFIG) $(EXTRA_CONFIGURE)
	cmake --build --preset linux --parallel $(JOBS) $(VERBOSE_FLAG)
	@echo "==> build/linux/bin/"

linux-arm64:
	$(call require_tool,aarch64-linux-gnu-gcc,Install gcc-aarch64-linux-gnu)
	$(call cmake_build,build/linux-arm64,-DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR=aarch64 \
	  -DCMAKE_C_COMPILER=aarch64-linux-gnu-gcc -DCMAKE_FIND_ROOT_PATH=/usr/aarch64-linux-gnu \
	  -DCMAKE_FIND_ROOT_PATH_MODE_LIBRARY=ONLY -DCMAKE_FIND_ROOT_PATH_MODE_INCLUDE=ONLY \
	  -DCMAKE_FIND_ROOT_PATH_MODE_PACKAGE=ONLY -DVDREAM_BUILD_GUI=OFF -DVDREAM_BUILD_STANDALONE=OFF)

mingw-x64:
	$(call require_tool,x86_64-w64-mingw32-gcc,Install mingw-w64)
	$(call cmake_build,build/mingw-x64,$(call mingw_args,x86_64,x86_64))

mingw-x86:
	$(call require_tool,i686-w64-mingw32-gcc,Install mingw-w64)
	$(call cmake_build,build/mingw-x86,$(call mingw_args,i686,x86))

android:
	$(call require_var,ANDROID_NDK,ANDROID_NDK=/path/to/ndk make android)
	@[ -f "$(ANDROID_NDK)/build/cmake/android.toolchain.cmake" ] || { echo "error: ANDROID_NDK does not look like an NDK: $(ANDROID_NDK)"; exit 1; }
	$(call android_build,$(ANDROID_ABI))

android-all: ## Android, all four ABIs
	$(call require_var,ANDROID_NDK,ANDROID_NDK=/path/to/ndk make android-all)
	$(foreach abi,$(ANDROID_ABIS),$(call android_build,$(abi))$(newline))


wasm: ## WebAssembly core module (needs the Emscripten SDK: EMSDK=/path/to/emsdk)
	$(call require_var,EMSDK,EMSDK=/path/to/emsdk make wasm)
	cmake --preset wasm
	cmake --build build/wasm

all: native

native: $(NATIVE_TARGET)

debug:
	@$(MAKE) --no-print-directory native CONFIG=Debug

gui:
	@$(MAKE) --no-print-directory native GUI=1

rebuild:
	@$(MAKE) --no-print-directory clean-native native

reconfigure:
	rm -f $(NATIVE_DIR)/CMakeCache.txt
	@$(MAKE) --no-print-directory native

BUILD   ?= $(NATIVE_DIR)
RUN_EXE  = $(BUILD)/bin/vdcore$(EXE)

run-vsmile:
	$(call require_var,ROM,make run-vsmile ROM=game.bin)
	"$(RUN_EXE)" -vsmile "$(ROM)" $(if $(BIOS),-bios "$(BIOS)")

run-baby:
	$(call require_var,ROM,make run-baby ROM=game.bin)
	"$(RUN_EXE)" -vsmilebaby "$(ROM)" $(if $(BIOS),-bios "$(BIOS)")

run-vflash:
	$(call require_var,ROM,make run-vflash ROM=game.cue BIOS=bios/)
	"$(RUN_EXE)" -vflash "$(ROM)" $(if $(BIOS),-bios "$(BIOS)") $(if $(CARD),-card "$(CARD)")

PREFIX ?= dist/$(notdir $(BUILD))

install:
	cmake --install $(BUILD) --prefix $(PREFIX) --config $(CONFIG)

package: install
	cmake -E tar cf $(PREFIX).zip --format=zip $(PREFIX)
	@echo "==> $(PREFIX).zip"

asan:
	$(call cmake_build,build/asan,$(ASAN_ARGS))

clang:
	$(call require_tool,clang,Install clang)
	$(call cmake_build,build/clang,-DCMAKE_C_COMPILER=clang -DVDREAM_BUILD_GUI=OFF)

doctor:
	@chk() { if command -v "$$1" >/dev/null 2>&1; then printf '  %-26s ok\n' "$$1"; else printf '  %-26s MISSING   (%s)\n' "$$1" "$$2"; fi; }; \
	echo "Host: $(HOST)   generator: $(GENERATOR)   jobs: $(JOBS)"; \
	echo "Always:";            chk cmake "cmake.org / package manager"; chk git "needed to download SDL3"; \
	echo "Linux / MSYS2:";     chk ninja "ninja-build"; chk gcc "build-essential / mingw-w64 toolchain"; chk clang "only for 'make clang'"; \
	echo "Cross from Linux:";  chk x86_64-w64-mingw32-gcc "mingw-w64"; chk i686-w64-mingw32-gcc "mingw-w64"; chk aarch64-linux-gnu-gcc "gcc-aarch64-linux-gnu"; chk qemu-aarch64 "qemu-user, to run ARM64 binaries"; \
	echo "Windows:";          chk cl "open a 'Developer Command Prompt' or just use make win-x64"; chk windeployqt "Qt, GUI deployment only"; \
	printf '  %-26s ' ANDROID_NDK; if [ -n "$(ANDROID_NDK)" ] && [ -d "$(ANDROID_NDK)" ]; then echo "ok ($(ANDROID_NDK))"; else echo "not set    (only for make android)"; fi

presets:
	cmake --list-presets

stats:
	@for d in build/*/; do [ -d "$$d" ] && printf '%-30s %7s files %8s\n' "$$d" "$$(find "$$d" -type f | wc -l)" "$$(du -sh "$$d" | cut -f1)"; done; true

print-%:
	@echo '$*=$($*)'

##@ Tests

# The V.Smile test cartridge needs nothing but a C compiler: this compiles that one
# file, runs it and writes tests/roms/vsmile_testrom.bin (a picture bouncing on
# black, runs on V.Smile and V.Smile Baby alike).
CC           ?= cc
TESTROM_SRC  := tests/vsmile_testrom.c
TESTROM_BIN  := tests/roms/vsmile_testrom.bin
TESTROM_TOOL := tests/.vsmile_testrom$(EXE)

testvsmile: ## Build tests/roms/vsmile_testrom.bin from assets/img/vritxy.bmp
	@mkdir -p tests/roms
	$(CC) -O2 -Wall -Wextra -o $(TESTROM_TOOL) $(TESTROM_SRC)
	./$(TESTROM_TOOL) assets/img/vritxy.bmp $(TESTROM_BIN)
	@rm -f $(TESTROM_TOOL)
	@echo "==> $(TESTROM_BIN)   (run it: make run-vsmile ROM=$(TESTROM_BIN))"

TESTVFLASH_SRC := tests/vflash_testrom.c
TESTVFLASH_BIN := tests/roms/vflash_testrom.bin
TESTVFLASH_TOOL := tests/.vflash_testrom$(EXE)

testvflash: ## Build tests/roms/vflash_testrom.bin (the spinning V.Dream mascot)
	@mkdir -p tests/roms
	$(CC) -O2 -Wall -Wextra -o $(TESTVFLASH_TOOL) $(TESTVFLASH_SRC) -lm
	./$(TESTVFLASH_TOOL) $(TESTVFLASH_BIN)
	@rm -f $(TESTVFLASH_TOOL)
	@echo "==> $(TESTVFLASH_BIN)   (run it: vdcore -vflash -bootbios -bios $(TESTVFLASH_BIN))"

check: ## Build everything and run the smoke tests
	@$(MAKE) --no-print-directory native
	ctest --test-dir $(BUILD) --output-on-failure

format: ## Apply .clang-format to the C and C++ sources
	$(call require_tool,clang-format,Install clang-format)
	find core debugger tests gui/src -name '*.c' -o -name '*.h' -o -name '*.cpp' | xargs clang-format -i

deps-ubuntu:
	sudo apt update
	sudo apt install -y build-essential cmake ninja-build git pkg-config clang \
	  libx11-dev libxext-dev libxcursor-dev libxi-dev libxrandr-dev libxfixes-dev libxss-dev \
	  libgl-dev libasound2-dev libwayland-dev libxkbcommon-dev

deps-ubuntu-cross:
	sudo apt install -y mingw-w64 gcc-aarch64-linux-gnu qemu-user libc6-arm64-cross

deps-msys2:
	pacman -S --needed mingw-w64-x86_64-toolchain mingw-w64-x86_64-cmake mingw-w64-x86_64-ninja git

clean-native:
	rm -rf $(NATIVE_DIR)

clean-win:
	rm -rf build/windows-x64 build/windows-x86 build/windows-arm64 build/msys2

clean-cross:
	rm -rf build/mingw-x64 build/mingw-x86 build/linux-arm64 build/android-*

clean-checks:
	rm -rf build/asan build/clang

clean:
	@for d in build/*/; do [ -f "$$d/CMakeCache.txt" ] && cmake --build "$$d" --target clean >/dev/null 2>&1 && echo "cleaned $$d"; done; true

distclean:
	rm -rf build dist

help:
	@awk 'BEGIN{FS=":.*## "; printf "\nUsage: make <target> [VAR=value]\n"} \
	  /^##@/{printf "\n\033[1m%s\033[0m\n", substr($$0,5); next} \
	  /^[a-zA-Z0-9_%-]+:.*## /{printf "  \033[36m%-18s\033[0m %s\n", $$1, $$2}' $(MAKEFILE_LIST)
	@echo ""
	@echo "Variables: CONFIG=$(CONFIG) JOBS=$(JOBS) GUI=$(GUI) QT_PREFIX=$(QT_PREFIX) ANDROID_ABI=$(ANDROID_ABI) V=1 (verbose) CMAKE_ARGS='...'"
	@echo ""

define newline


endef

.PHONY: help all native debug gui rebuild reconfigure win-x64 win-x86 win-arm64 win-all msys2 \
        linux linux-arm64 mingw-x64 mingw-x86 android android-all run-vsmile run-baby run-vflash \
        install package asan clang doctor presets stats testvsmile testvflash check format deps-ubuntu deps-ubuntu-cross deps-msys2 \
        clean-native clean-win clean-cross clean-checks clean distclean

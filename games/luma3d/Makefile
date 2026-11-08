# One source tree and executable; --720p selects the Neo display profile.
CC ?= cc
RISCV_CC ?= ../../linux/build/userbin/riscv32-prodock-linux-gcc
BUILD ?= build
CPPFLAGS = -Iminigames -Iinclude -Iworld -I../../fw_console -I../../linux/drivers
CFLAGS = -std=c11 -O2 -Wall -Wextra -Werror -Wno-misleading-indentation -ffp-contract=off -ffunction-sections -fdata-sections
LDFLAGS = -Wl,--gc-sections
LDLIBS = -lm
include sources.mk
ASSET_RESOURCES := assets/game_assets.l3ap assets/cloud_400.rgb565 assets/cloud_640.rgb565
HEADERS := $(wildcard include/*.h include/*.inc minigames/*.h world/*.h) \
  ../../fw_console/gpu.h ../../fw_console/gpu_v1.h ../../fw_console/gpu_geometry.h \
  ../../linux/drivers/prodock-uapi.h ../../linux/drivers/prodock-validate.h
.PHONY: all riscv test source-list regenerate-assets
all: $(BUILD)/luma3d-host
riscv: $(BUILD)/luma3d-riscv
$(BUILD)/luma3d-host: $(GAME_SOURCES) $(HEADERS) $(ASSET_RESOURCES) Makefile sources.mk
	mkdir -p $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(GAME_SOURCES) $(LDFLAGS) $(LDLIBS) -o $@
$(BUILD)/luma3d-riscv: $(GAME_SOURCES) $(HEADERS) $(ASSET_RESOURCES) Makefile sources.mk
	mkdir -p $(BUILD)
	$(RISCV_CC) $(CPPFLAGS) $(CFLAGS) -static $(GAME_SOURCES) $(LDFLAGS) $(LDLIBS) -o $@
# This target also lets test runners use the authoritative source list.
source-list:
	@printf '%s\n' $(GAME_SOURCES)
test: $(BUILD)/luma3d-host
	python3 tests/run_current.py --out $(BUILD)/current-tests
	python3 tests/test_world_game.py
	python3 tests/test_asset_pack.py
	python3 tests/test_asset_export.py --out $(BUILD)/asset-export.json

# Explicit authoring step; normal builds use the committed resource pack.
regenerate-assets:
	python3 world/export_c.py

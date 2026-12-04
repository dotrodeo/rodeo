# rodeo-002 — shared build rules for every rodeo-002 app.
#
# Each app Makefile sets TARGET and CPP_SOURCES, then includes this:
#
#   TARGET      = my_app
#   CPP_SOURCES = src/main.cpp
#   include ../common/app.mk
#
# It adds the shared code (../common), links DaisySP-LGPL, builds for the Daisy
# bootloader by default, and refuses mismatched flashes. Apps live one level
# below instruments/rodeo-002/firmware, which fixes the relative paths here.
#
# The instrument (synth/) builds on the Rev B SDK, the default here. The two
# benchmarks are Seed-only programs measured on Rev A, and set RODEO_ROOT to the
# frozen Rev A SDK themselves.

RODEO_ROOT ?= ../../../../rodeo-sdk

# The real effects and voice engines, shared by every app.
C_INCLUDES += -I../common

# Space's Reverb is DaisySP-LGPL's ReverbSc. rodeo-002 firmware is always open
# source, so linking LGPL is fine (concept doc, *Firmware platform*).
USE_DAISYSP_LGPL = 1

# rodeo-002 runs under the Daisy bootloader, so that is the default.
# APP_TYPE decides BOTH the memory map the program is linked for AND the address
# `program-dfu` writes it to, and the two must agree: a bootloader build flashed
# with the plain default lands on 0x08000000, overwrites the bootloader, and
# then crashes silently on boot. The bootloader and the ST ROM DFU also share
# a USB ID, so dfu-util reports success either way. Defaulting here means plain
# `make` and `make program-dfu` agree without anyone remembering a flag.
# Plain internal-flash builds: `make APP_TYPE=BOOT_NONE` (then also pass it to
# program-dfu -- and note that replaces the bootloader).
APP_TYPE ?= BOOT_SRAM

# Switching APP_TYPE doesn't make anything out of date, so make would happily
# keep the image linked for the OTHER memory map. Wipe the build whenever the
# mode changes. This also makes a mismatched `program-dfu` fail loudly -- there
# is no binary left to flash -- instead of writing to the wrong address.
# Only a stamp that says otherwise wipes it, and the SDK's own stamps (the USB
# port, the host protocol: build/.usb-hs and the like) are kept, or each would
# wipe the build for the other on every run.
BUILD_DIR ?= build
_LAST_APP_TYPE := $(shell cat $(BUILD_DIR)/.app_type 2>/dev/null)
ifneq ($(_LAST_APP_TYPE),)
ifneq ($(_LAST_APP_TYPE),$(APP_TYPE))
_KEEP_STAMPS := $(wildcard $(BUILD_DIR)/.usb-* $(BUILD_DIR)/.host-*)
$(shell rm -rf $(BUILD_DIR) && mkdir -p $(BUILD_DIR) $(if $(_KEEP_STAMPS),&& touch $(_KEEP_STAMPS)))
endif
endif
$(shell mkdir -p $(BUILD_DIR) && echo $(APP_TYPE) > $(BUILD_DIR)/.app_type)

include $(RODEO_ROOT)/common/rodeo.mk

# rodeo-demo: a small synth and sampler for Rev B, played over USB-MIDI (or TRS
# MIDI) from a pot bank and an encoder bank on the satellite chain, recorded over
# USB audio. See ../docs/RODEO_DEMO_CONCEPT.md and src/main.cpp.
#
#   make                  build for Rev B's USB-C (`make RODEO_USB=fs`: the Seed's micro-USB)
#   make flash            build, into the bootloader, flash, then the protocol test
#                         (the SDK's, rodeo-sdk/docs/guides/flashing.mdx); tools/flash.sh
#                         is the same, and `make flash FLASH_TEST=` skips the test
#   make AUDIO_BITS=24    24-bit USB audio: direct ports only, not behind a hub
#   make -C tests test    the synth on the host, through the real DaisySP: headroom,
#                         filter stability, preset levels (tests/synth_test.cpp)
TARGET       = rodeo-demo
CPP_SOURCES  = src/main.cpp src/synth.cpp src/samples.cpp src/panel.cpp src/usb_audio.cpp src/disk.cpp src/presets.cpp \
               src/params.cpp src/remote.cpp src/cc.cpp src/preset_text.cpp src/trs.cpp \
               $(RODEO_ROOT)/common/audio_4x4.cpp \
               $(RODEO_ROOT)/common/sat_chain.cpp $(RODEO_ROOT)/common/sat_chain_port.cpp \
               $(RODEO_ROOT)/common/host.cpp
RODEO_ROOT   = ../../../rodeo-sdk
RODEO_USB   ?= hs
TUSB_CLASSES = audio/audio_device.c cdc/cdc_device.c midi/midi_device.c msc/msc_device.c
USE_FATFS    = 1
# The reverb is DaisySP-LGPL's ReverbSc. rodeo-demo is open source, so linking
# LGPL is fine.
USE_DAISYSP_LGPL = 1

AUDIO_BITS  ?= 16

# After `make flash`: the board is back and speaks the protocol
FLASH_TEST ?= python3 tools/midi_protocol_test.py

include $(RODEO_ROOT)/common/tinyusb.mk

ifeq ($(filter 16 24,$(AUDIO_BITS)),)
$(error AUDIO_BITS must be 16 or 24, not '$(AUDIO_BITS)')
endif
C_DEFS += -DAUDIO_BITS=$(AUDIO_BITS)
# The commit, for the host protocol's hello (remote.cpp)
C_DEFS += -DBUILD_ID=\"$(shell git rev-parse --short HEAD 2>/dev/null || echo unknown)\"
# As tinyusb.mk does for the port: a stamp says which depth build/ holds, and
# changing it rebuilds from scratch.
ifeq ($(wildcard build/.bits-$(AUDIO_BITS)),)
$(shell rm -rf build && mkdir build && touch build/.usb-$(RODEO_USB) build/.bits-$(AUDIO_BITS))
endif
include $(RODEO_ROOT)/common/rodeo.mk

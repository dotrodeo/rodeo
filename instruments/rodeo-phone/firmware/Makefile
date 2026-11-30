# rodeo-phone: a phone as Rodeo's effects unit. Rodeo's synth goes to an iPhone over
# USB audio, the phone's effects app sends it back, and the line outs mix the two.
# See ../docs/RODEO_PHONE_CONCEPT.md and src/main.cpp.
#
#   make                  build for Rev B's USB-C (`make RODEO_USB=fs`: the Seed's micro-USB)
#   make flash            build, reboot the board into its bootloader, flash, check it
#                         came back (rodeo-sdk/docs/guides/flashing.mdx)
#   make AUDIO_BITS=24    24-bit USB audio, for computers: iOS doesn't take Rodeo's input
#                         at 24-bit (2026-11-29), so 16-bit is the default
#   make -C tests test    the arpeggiator on the host (tests/arp_test.cpp)
TARGET       = rodeo-phone
CPP_SOURCES  = src/main.cpp src/synth.cpp src/arp.cpp src/panel.cpp src/usb_audio.cpp \
               $(RODEO_ROOT)/common/audio_4x4.cpp \
               $(RODEO_ROOT)/common/sat_chain.cpp $(RODEO_ROOT)/common/sat_chain_port.cpp
C_SOURCES    = src/usb_descriptors.c
RODEO_ROOT   = ../../../rodeo-sdk
RODEO_USB   ?= hs
TUSB_CLASSES = audio/audio_device.c cdc/cdc_device.c midi/midi_device.c
# The reverb is DaisySP-LGPL's ReverbSc, through rodeo-demo's synth. rodeo-phone is
# open source, so linking LGPL is fine.
USE_DAISYSP_LGPL = 1

AUDIO_BITS  ?= 16

include $(RODEO_ROOT)/common/tinyusb.mk

ifeq ($(filter 16 24,$(AUDIO_BITS)),)
$(error AUDIO_BITS must be 16 or 24, not '$(AUDIO_BITS)')
endif
C_DEFS += -DAUDIO_BITS=$(AUDIO_BITS)
# As tinyusb.mk does for the port: a stamp says which depth build/ holds, and
# changing it rebuilds from scratch.
ifeq ($(wildcard build/.bits-$(AUDIO_BITS)),)
$(shell rm -rf build && mkdir build && touch build/.usb-$(RODEO_USB) build/.bits-$(AUDIO_BITS))
endif
include $(RODEO_ROOT)/common/rodeo.mk

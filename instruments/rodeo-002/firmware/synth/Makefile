# rodeo-002 — the instrument, on Rev B. Build rules are in ../common/app.mk.
#
#   make                 build for Rev B's USB-C (`make RODEO_USB=fs`: the Seed's micro-USB)
#   make flash           build, into the bootloader, flash (the SDK's tools/flash.sh)
#
# The platform's drivers (4x4 audio, the satellite chain, the OLED transport,
# TinyUSB) are the Rev B SDK's, in rodeo-sdk/common.

TARGET       = synth
RODEO_ROOT   = ../../../../rodeo-sdk
CPP_SOURCES  = src/main.cpp \
               $(RODEO_ROOT)/common/audio_4x4.cpp \
               $(RODEO_ROOT)/common/sat_chain.cpp \
               $(RODEO_ROOT)/common/sat_chain_port.cpp \
               $(RODEO_ROOT)/common/oled_ssd130x_bulk.cpp
RODEO_USB   ?= hs
TUSB_CLASSES = cdc/cdc_device.c midi/midi_device.c

include $(RODEO_ROOT)/common/tinyusb.mk
include ../common/app.mk

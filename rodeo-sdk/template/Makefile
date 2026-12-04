# Rodeo app template. Copy this whole folder to examples/<name>/ to start a new
# app, then edit TARGET + CPP_SOURCES, and the USB identity in src/tusb_config.h.
# If you copy it two levels below rodeo-sdk/ (like examples/<name>/), delete the
# RODEO_ROOT line below — ../.. is the default.
#
#   make                 Rev B: USB on the motherboard's USB-C
#   make RODEO_USB=fs    a bare Seed: USB on its own micro-USB
#   make flash           build, flash over the USB-C, check it came back
RODEO_ROOT := ..

TARGET       = rodeo-app
CPP_SOURCES  = src/main.cpp
RODEO_USB   ?= hs
TUSB_CLASSES = cdc/cdc_device.c midi/midi_device.c

include $(RODEO_ROOT)/common/tinyusb.mk
include $(RODEO_ROOT)/common/rodeo.mk

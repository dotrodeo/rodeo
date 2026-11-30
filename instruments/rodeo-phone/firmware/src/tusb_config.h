// TinyUSB configuration for rodeo-phone: UAC1 audio (stereo out + stereo in, 48 kHz,
// 16-bit (24 for computers), asynchronous with feedback) + MIDI + CDC serial, on the port the build chose
// (Rev B's USB-C by default). rodeo-demo's, with usb_device's stereo descriptor
// (usb_descriptors.c) and no disk mode. See common/usb_port.h and
// planning/REV_B_PLAN.md, "USB".
#pragma once

#include "usb_port.h"
#include "usb_desc.h"

// What the computer sees (common/usb_desc.h). pid.codes test IDs: for
// development only; a product needs IDs of its own.
#define RODEO_USB_LAYOUT       RODEO_USB_CUSTOM // usb_descriptors.c
#define RODEO_USB_VID          0x1209
#define RODEO_USB_PID          0x0006
#define RODEO_USB_MANUFACTURER "DOT RODEO"
#define RODEO_USB_PRODUCT      "Rodeo Phone"
#define RODEO_USB_NAME_AUDIO   "Rodeo Phone" // the audio interface: what macOS and iOS list

#define CFG_TUSB_MCU OPT_MCU_STM32H7
#define CFG_TUSB_OS  OPT_OS_NONE

#define BOARD_TUD_RHPORT  RODEO_USB_RHPORT
#define CFG_TUD_ENABLED   1
#define CFG_TUD_MAX_SPEED OPT_MODE_FULL_SPEED

// DWC2 in slave mode: the CPU moves FIFO data, no DMA, so no cache maintenance.
#define CFG_TUSB_MEM_SECTION
#define CFG_TUSB_MEM_ALIGN __attribute__((aligned(4)))

#define CFG_TUD_ENDPOINT0_SIZE 64

#define CFG_TUD_AUDIO  1
#define CFG_TUD_CDC    1
#define CFG_TUD_MIDI   1
#define CFG_TUD_MSC    0
#define CFG_TUD_HID    0
#define CFG_TUD_VENDOR 0

//------------- Audio -------------//
// UAC1, as in usb_device: its full-speed feedback (10.14) is the one every OS takes.
// Two channels each way, (48 + 1) frames a packet: 196 bytes at 16-bit. 16-bit by
// default: at 24-bit (294 bytes) an iPhone plays to Rodeo but no app sees Rodeo's
// input, though macOS records it (2026-11-29). `make AUDIO_BITS=24` for computers.
#ifndef AUDIO_BITS
#define AUDIO_BITS 16
#endif
#define AUDIO_SAMPLE_RATE      48000
#define AUDIO_N_CHANNELS       2
#define AUDIO_BITS_PER_SAMPLE  AUDIO_BITS
#define AUDIO_BYTES_PER_SAMPLE (AUDIO_BITS / 8) // packed
#define AUDIO_EP_SZ \
    TUD_AUDIO_EP_SIZE(false, AUDIO_SAMPLE_RATE, AUDIO_BYTES_PER_SAMPLE, AUDIO_N_CHANNELS)

#define CFG_TUD_AUDIO_CTRL_BUF_SZ 64

#define CFG_TUD_AUDIO_ENABLE_EP_OUT       1 // computer -> Rodeo
#define CFG_TUD_AUDIO_ENABLE_FEEDBACK_EP  1 // asynchronous: the codec clock leads
#define CFG_TUD_AUDIO_FUNC_1_EP_OUT_SZ_MAX AUDIO_EP_SZ
// FIFO-count feedback needs at least 4 packets of buffer
#define CFG_TUD_AUDIO_FUNC_1_EP_OUT_SW_BUF_SZ (4 * AUDIO_EP_SZ)

#define CFG_TUD_AUDIO_ENABLE_EP_IN        1 // Rodeo -> computer
#define CFG_TUD_AUDIO_EP_IN_FLOW_CONTROL  1 // packet size follows the FIFO level
#define CFG_TUD_AUDIO_FUNC_1_EP_IN_SZ_MAX AUDIO_EP_SZ
#define CFG_TUD_AUDIO_FUNC_1_EP_IN_SW_BUF_SZ (4 * AUDIO_EP_SZ)

//------------- CDC, MIDI -------------//
#define CFG_TUD_CDC_RX_BUFSIZE 256
#define CFG_TUD_CDC_TX_BUFSIZE 512
#define CFG_TUD_CDC_EP_BUFSIZE 64

#define CFG_TUD_MIDI_RX_BUFSIZE 64
#define CFG_TUD_MIDI_TX_BUFSIZE 64

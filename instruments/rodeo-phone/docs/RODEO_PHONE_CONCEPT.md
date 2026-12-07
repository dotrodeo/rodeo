---
title: "rodeo-phone — Concept"
tags: [rodeo, rodeo-phone, instrument, concept, rev-b, synth, usb-audio, ios]
status: working on an iPhone at 16-bit (2026-11-29)
created: 2026-11-29
updated: 2026-11-30
---

# rodeo-phone — Concept

**What it is:** a phone as Rodeo's effects unit. Rodeo plugs into an iPhone over
USB-C and shows up there as a class-compliant audio interface (no driver). Rodeo's
synth goes to the phone, an iOS effects app processes it, and the processed sound
comes back to Rodeo, where it is mixed with the dry synth and sent to the 3.5 mm
outputs. Like the other instruments it is a reference build: it shows what one USB
cable to a phone adds to the platform.

## Decided (maintainer, 2026-11-29)

| | |
|---|---|
| Hardware | **Rev B**, the panel USB-C through the USB-C power board (`RODEO_USB=hs`) |
| Phone | **USB-C iPhone, cable straight in.** Rodeo runs on the phone's power, as rodeo-demo did on 2026-11-02 (no cell fitted) |
| To the phone | **Rodeo's own synth**, stereo |
| Outputs | **OUT 1/2: the mix** (dry synth + the phone's return); **OUT 3/4: the dry synth**, for monitoring or A/B |
| External input | **None in this iteration.** No guitar or line input: the Seed's inputs need ≈4 Vpp and the CS4272's present ≈7.5 kΩ, neither suits a pickup, and the CS4272's ADC has the SDOUT layout fault |
| Synth | **rodeo-demo's synth, copied** without the sampler, presets and SD card. rodeo-demo isn't touched |
| Played by | **TRS MIDI, USB-MIDI from an iOS app, and a built-in arpeggiator** that plays a pattern on its own |
| USB audio | **UAC1 2×2, 48 kHz, 16-bit**, asynchronous with feedback: `usb_device`'s stereo descriptor (proven on macOS 2026-10-18), 196-byte packets. Planned as 24-bit; iOS didn't take Rodeo's input at 24-bit (2026-11-29), so 16-bit is the default and `AUDIO_BITS=24` is for computers |
| Name | `instruments/rodeo-phone`, USB product "Rodeo Phone" |

## Signal path

```
TRS MIDI ──┐
USB-MIDI ──┼─► arp ─► synth (8 voices) ─► s ─┬──────────────────────────► USB in 1/2 ─► phone app
           │                                 │                                              │
           │                                 ├─► OUT 3/4  (dry)                             │
           │                                 └─► × dry ─┐                                   │
           │                                            ├─► × master ─► OUT 1/2             │
           │                          USB out 1/2 ─► × wet ┘                 ◄──────────────┘
```

* **The send is fixed at unity.** The phone always gets the full synth, whatever
  the dry knob does, so turning the dry level down gives you the phone's effect alone.
* **Rodeo's own chorus and reverb stay in the synth, off by default** (`fx_mix` 0):
  the phone is the effects unit. MIDI CC can bring them back.
* What the phone plays to Rodeo when no effects app is running (system sounds,
  music) is the "wet" signal too: turn the wet pot down to silence it.

## The panel: one pot bank and one encoder bank, a second pot bank optional

Fixed map, no screen, like rodeo-demo. Of each kind, the first bank after the Seed
on the chain is bank 1.

```
Pot bank 1: the mix                 Pot bank 2 (optional): the sound
Pot 1  dry synth level              Pot 5  resonance
Pot 2  phone return (wet) level     Pot 6  filter envelope amount
Pot 3  master, OUT 1/2              Pot 7  attack
Pot 4  cutoff                       Pot 8  release

Encoder bank 1
E1 turn  synth shape; held, octave      tap  mono on / off
E2 turn  tempo (40..240 BPM)            tap  arpeggiator on / off
E3 turn  arp pattern                    tap  latch on / off
E4 turn  gate length                    tap  rate: 1/8, 1/16, 1/16 triplets
```

* **Arp patterns:** up, down, up-down, as played, random, and *riff*, a built-in
  two-bar figure. With the arp on and no keys held (and nothing latched), it plays the
  riff, transposed by the last key played, so Rodeo makes sound with nothing attached
  but the phone.
* **Latch** keeps the last chord after the keys are let go; a new chord replaces it.
* **MIDI clock:** when 24 ppqn clock arrives (USB or TRS), the arp follows it instead
  of E2's tempo; Start and Stop start and stop it (pulses with no Start run it too).
  Clock that stops for a second hands the tempo back to E2. The arp still needs E2's
  tap to be on.
* **MIDI CCs** (USB or TRS, any channel): 1 filter envelope, 7 master, 71 resonance,
  72 release, 73 attack, 74 cutoff, 91 Rodeo's own chorus and reverb, 64 sustain,
  120/123 all notes off. A CC holds until its pot moves.
* **LEDs:** the pot banks are bright while notes sound, and show the USB audio the
  host has open: steady both ways, a slow blink one way only, a fast blink none (with
  the phone as host there's no serial port to ask). Encoder bank 1 is steady with the
  arp off and flashes on each step with it on.
* **Levels** (host render, `tests/render_test.cpp`): the arp through the synth sends
  the phone about −25 dBFS RMS with peaks near 0.3 in poly, and about −17 dBFS with
  peaks near 0.6 in mono (E1's tap): the synth's eight-voice headroom
  (rodeo-demo's 1/√8) is spent on one arp voice in poly. Roughly a guitar DI's level,
  which suits amp-sim apps; mono is the hotter choice.
* Without pot bank 2, its parameters stay where MIDI CC puts them.

## USB

One composite device, as rodeo-demo's but stereo audio: **audio 2×2 + MIDI + serial**,
no disk mode (no SD card). The descriptor is `examples/usb_device`'s stereo UAC1 one
(channels L/R, so iOS sees a stereo pair), in the firmware as a `RODEO_USB_CUSTOM`
layout. **No SDK change:** `common/usb_uac1.h` is fixed at four channels, and making
it take two would have touched every 4×4 firmware's descriptor. Development IDs from
pid.codes' test range, `1209:0006`: a product needs its own.

The serial port: `s` state; `B` reboots into the bootloader for `make flash` (the SDK's
`rodeo::UsbTask`, which also reconnects if a host misses the device at power-up).
`usb-desc` gets a golden file for rodeo-phone, like every firmware.

## Latency

The round trip a player hears is Rodeo → phone → app → Rodeo, all of it on OUT 1/2:

| Stage | Estimate |
|---|---|
| Rodeo's audio block (16 frames) | 0.33 ms |
| Rodeo's OUT FIFO, held about half full by the feedback | ~2 ms |
| The IN path: one packet a millisecond | ~1–2 ms |
| iOS: the app's I/O buffer (BIAS FX lets you pick 64–256 frames) and the system's | 3–12 ms |
| The app's own processing (amp sims with lookahead or oversampling) | 0–5 ms |

**Aim: under 15 ms** from key to OUT 1/2 at a 128-frame iOS buffer. It gets measured
on the bench: the arp's riff to the phone and back, OUT 3/4 (dry) and OUT 1/2 (wet
only) recorded side by side on the Mac; the offset between them is the round trip.
macOS measured 31 ms for the same loop on 2026-10-18, mostly the Mac's own buffering.

## What's already proven, and what isn't

| Piece | Where | |
|---|---|---|
| USB audio on an iPhone, phone-powered | rodeo-demo, 2026-11-02: GarageBand, 4×4 at 16-bit | proven |
| Stereo UAC1 at 24-bit, this descriptor | usb_device, macOS, 2026-10-18 (bare Seed, micro-USB) | proven on macOS only |
| The synth, eight voices | rodeo-demo, Rev B | proven |
| Chain, TRS MIDI, both codecs | bring-up 02, 03, 05 | proven |
| **2×2 on iOS** | 2026-11-29, Rev B, phone-powered, no power warning. **24-bit:** enumerates and plays back to Rodeo (Spotify), but no app sees Rodeo's input (GarageBand, BIAS FX, AmpliTube), though the same build records on macOS. **16-bit: works both ways**: AmpliTube's input meter follows the riff and its delay comes back on OUT 1/2 | proven at 16-bit; 24-bit input on iOS fails (that build also lacked the SDK's USB task and the LED, so 16-bit is the likely but not the only difference) |
| **iOS: an effects app holding the audio while a MIDI app plays Rodeo** | 2026-11-29, AmpliTube with a MIDI app playing Rodeo | proven |
| **Round trip through the phone** | 2026-11-29, AmpliTube: no delay the player can hear (not yet measured) | proven by ear |
| **A bad cable** | 2026-11-29: moving the phone froze both apps' meters while Rodeo played on (streams still open, dry audio fine); iOS saw no disconnect until the unplug. Gone with another cable | a cable fault; if it comes back with good cables, a stall watchdog that reconnects is the firmware's answer |
| **Phone power with the arp and eight voices** | | to watch: iOS cuts accessories that draw too much |

## Build and flash (on the Mac)

```sh
cd instruments/rodeo-phone/firmware
make                      # Rev B's USB-C; 16-bit USB audio
make -C tests test        # the arp and a render through the synth, on the host
```

`make flash` (the SDK's, `rodeo-sdk/docs/guides/flashing.mdx`) reboots the board into
its bootloader by itself (over serial `B` from rodeo-phone, or the MIDI dfu from
rodeo-demo), flashes, and waits for it to come back; if it can't reach the board it
asks for the power switch. With the Mac still the host, the serial port says each
control's change, and `s` prints the state: check it says 1 pot bank (or 2) and the
encoder bank, and that the arp runs (tap E2) before moving to the phone.
A quick check on the Mac first: Audio MIDI Setup lists "Rodeo Phone" with 2 in and
2 out at 48 kHz, 16-bit.

## Testing on the iPhone

1. Plug the iPhone into the panel USB-C, no cell fitted. Nothing to install: Control
   Center's audio output (or a recording app's input) should list **Rodeo Phone**.
2. Tap E2: the riff plays on OUT 3/4 (dry) and on OUT 1/2 (pot 1 up, pot 3 up).
3. Open **BIAS FX**, choose Rodeo Phone as its input and output (input 1/2, or 1 as
   mono), pick a preset. Turn pot 1 (dry) down and pot 2 (wet) up: the riff comes back
   processed. Then try **GarageBand** (an audio track with an effect, monitoring on)
   and, if it's to hand, **AUM**, which runs any AUv3 effect on the input.
4. With the phone as the host there's no serial port to read. The LEDs say what's
   running: encoder bank 1 flashing means the arp is playing; the pot banks lit means
   notes are sounding. If OUT 3/4 plays but nothing comes back on OUT 1/2 with pot 2
   up, the phone isn't sending audio to Rodeo (the app's output isn't Rodeo Phone).
5. Watch for: crackles (USB underruns), a wrong pitch (the rate isn't 48 kHz), and
   iOS's "accessory uses too much power" alert.
6. The round trip: record OUT 3/4 and OUT 1/2 (pot 1 down, pot 2 up, a clean preset)
   on two channels of an interface, and measure the offset between the riff's notes.
7. MIDI from the phone: with BIAS FX running, open a MIDI keyboard app and play
   Rodeo Phone. If iOS keeps both going, the arp follows the keys (or the synth plays
   them straight, arp off).

## Open

* The 1/4" jack board would suit a guitar later; a Hi-Z preamp board (on the ribbon's
  spare `+5V_A`) is the way in for an instrument input.
* Pages for more of the synth once the OLED is fitted, as rodeo-demo.

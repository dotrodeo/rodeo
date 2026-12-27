---
title: "rodeo-groovebox — plan"
tags: [rodeo, rodeo-groovebox, instrument, plan, rev-b, sequencer, raspberry-pi, usb-host, usb-audio, usb-midi]
status: planned; the maintainer answered the open questions 2026-12-01. The firmware (steps 3-5) is written and host-tested, not yet run on a Rodeo: instruments/rodeo-groovebox/docs/RODEO_GROOVEBOX_CONCEPT.md
created: 2026-12-01
updated: 2026-12-01
---

# rodeo-groovebox — plan

**What it is:** a four-track groovebox on Rev B, with a Raspberry Pi drawing its
screen on HDMI. The Rodeo makes the sound and keeps the time; the Pi draws, and is
the USB host that a USB keyboard plugs into. Like the other instruments it is a
reference build, and a demo: it shows what a Rodeo plus a small Linux computer adds
up to. It can be a little rough.

The look is approved as a starting point (2026-12-01):
`instruments/rodeo-groovebox/visual-prototype/index.html`, line art on black, one
pastel per track, one shared world the four tracks draw together, and a page per
track that draws what its controls do. This plan is about everything behind it.

## Decided so far (maintainer)

| | |
|---|---|
| Name | `instruments/rodeo-groovebox` |
| Hardware | Rev B motherboard and its satellites, plus a **Raspberry Pi Zero W** (the one on hand) on its **own power** |
| Link | **USB, the Pi as host.** Easier than an SPI slave on the Rodeo, and the demo can be sloppy |
| Pi software | **Linux to start** (Raspberry Pi OS Lite); bare metal maybe later |
| Input | **TRS MIDI**, and **USB MIDI through the Pi** from a USB keyboard |
| Scope | **4 tracks** (one drum, three synth), **16 steps**, 8 patterns per track |
| Priority | **The visuals.** Impressive for a synth: flat 2D, not 3D |
| Look | The prototype at `f22f456` (see above); not light, not cute |
| Step entry | **Encoders only.** No step keys |
| Drum track | **Eight lanes in one row per step**, to try and see how it feels |
| USB audio to the Pi | **The mix on 1/2 is enough**; no stems |
| Browser | **The screen also builds for a browser**, to make testing easier |

## Architecture

```
                       ┌──────────────────── Rodeo (Rev B) ─────────────────────┐
TRS MIDI in ──────────►│ MIDI in ─┐                                              │
                       │          ├─► sequencer ─► 8 voices ─► mix + FX ─┬─► OUT 1/2
 pot banks, encoder ──►│ panel ───┘   (the clock,   (drums: kit samples; ├─► OUT 3/4 (see below)
 banks (satellite      │              in the audio  three synth tracks)  │
 chain)                │              callback)                          │
                       │                  │                              │
                       │   step notes, MIDI clock     host protocol      │ USB audio in 1/2
                       │                  │           (state, patterns)  │
                       └──────────────────┼───────────────────┼──────────┼──────────┘
                                          ▼  USB-C, the Rodeo a device   ▼
                                  ┌────────────── powered USB hub ──────────────┐
                                  │                                             │
USB keyboard ────────────────────►│                                             │
                                  └──────────────────────┬──────────────────────┘
                                                         ▼ micro-USB OTG, the Pi the host
                       ┌─────────────────────── Raspberry Pi ───────────────────────┐
                       │ keyboard ─► forwarded to the Rodeo's MIDI in (pass-through)  │
                       │ USB audio ─► spectrum, levels, waveform ─┐                   │
                       │ step notes, clock ───────────────────────┼─► the screen ─► HDMI
                       │ host protocol state, patterns ───────────┘   (raylib, GLES2) │
                       └─────────────────────────────────────────────────────────────┘
```

**The Rodeo is a whole instrument without the Pi.** The sequencer, its clock and
every sound live in the firmware. With the Pi unplugged, still booting or crashed,
TRS MIDI plays it, the panel edits it, and the outputs sound. What the Pi adds is
the screen and the USB keyboard.

**The Pi only draws and forwards.** It holds no musical state of its own. Everything
it shows comes from the Rodeo, so a Pi that reboots picks up where the Rodeo is.

### Three feeds for the visuals

Graphics look impressive when they move with the music, so the Pi gets three
streams, each for what it does best:

| Feed | What it is | What the screen uses it for | Timing |
|---|---|---|---|
| **USB audio** | The Rodeo's mix on USB in 1/2, recorded by the Pi like any USB sound card | Spectrum, loudness, waveform: the stars' twinkle, the contours' shimmer, overall glow | ~5–10 ms behind the sound (the Pi's capture period) |
| **A note per step** | Every step the sequencer plays, sent as a MIDI note on USB MIDI, one channel per track | The hits: kick rings, snare triangles, hat sparks, bass hills, the swimmer's dart, the moon's halo; the grid's flashes | 1–2 ms (one USB frame) |
| **MIDI clock** | 24 per quarter note, with Start, Stop and Song Position | The playhead, smooth at any tempo, and anything that moves on the beat | 1–2 ms |
| **Host protocol state** | The SDK's stream: parameters, transport, selected track and page, pattern revisions | Everything that isn't a hit: the pages' sliders and graphs, mutes, which pattern | up to 50 ms, by design |

The state stream is capped at 20 a second and goes quiet when nothing changes, which
is right for sliders but too coarse and too late for a playhead, so the playhead comes
from MIDI clock, not from the state. Notes and clock are standard MIDI, so a DAW or a
second instrument on the TRS out can use them too.

Audio is the one feed the screen could live without: notes and clock already drive
every hit. If the bench shows USB audio through the hub is unreliable on the Pi
(below), the world keeps working from notes, with levels estimated from velocities.

## The link

### USB on the Rodeo

The SDK's `RODEO_USB_AUDIO_CDC_MIDI` layout, unchanged: 4×4 UAC1 at 48 kHz, 16-bit,
with MIDI and serial, the same as rodeo-demo. No custom descriptor, no SDK change.

| USB channel | Carries |
|---|---|
| In 1/2 (to the Pi) | The stereo mix, as on OUT 1/2 |
| In 3/4 (to the Pi) | Unused (silence). Per-track energy comes from the step notes instead |
| Out 1/2, 3/4 (from the Pi) | Unused. A computer in the Pi's place could play into OUT 3/4, as on rodeo-demo |

USB product "Rodeo Groovebox", development IDs from the pid.codes test range (a new
PID, added to `usb_desc.h`'s list), and a golden file for `usb-desc`, like every
firmware.

### MIDI from the Rodeo (USB, and optionally TRS out)

| Message | When |
|---|---|
| Note on / off, channel 1 drums, 2 bass, 3 lead, 4 chords | Each step as it plays; the drums' note is the kit lane (36 up), the others the step's note(s); the off at the gate's end |
| Clock (`F8`), 24 ppqn | Always while playing; also while stopped if external sync is off, so the screen can animate at tempo |
| Start, Stop, Continue, Song Position | With the transport |

TRS out sends the clock, or the clock and notes, when `trsout` says so (off by
default, so a TRS cable to a synth doesn't get notes it didn't ask for). The host protocol keeps its rule: it
never claims a channel message. These notes and clock are the firmware's own MIDI.

### MIDI into the Rodeo (TRS, or USB from the Pi)

- **Notes, any channel,** play the selected track, and record into it while recording
  is armed and the transport runs (quantised to the nearest step).
- **Clock in**, as rodeo-phone does: with external sync on, 24 ppqn clock on either
  port drives the sequencer; Start and Stop run it; clock that stops for a second
  hands the tempo back to the panel.
- **CCs** for the selected track's page, so a controller with knobs edits what the
  screen shows. The map gets drawn up with the panel (below).

### The host protocol: what the Rodeo reports

Through `rodeo::Host`, unchanged. The Pi is just another host, like the console.

**Parameters** (the table). Ids are 0–127, so per-track parameters get a block of 24
ids each and the globals sit above:

| Ids | What |
|---|---|
| 0–23 | Track 1 (drums): kit, tune, decay, filter cutoff and resonance, level, pan, FX send, … |
| 24–47 | Track 2 (bass): the synth's shape, cutoff, resonance, envelope amount, attack, decay, sustain, release, glide, level, pan, FX send, … |
| 48–71 | Track 3 (lead): the same set |
| 72–95 | Track 4 (chords): the same set, plus the chord shape |
| 96– | Global: tempo, swing, FX type and time, master level, selected track, selected page, external sync, TRS out |

Each parameter's `pot` stays empty: the pots follow the selected track and page,
which a fixed `pot` can't say. The console still sees and sets every parameter, so a
computer in the Pi's place gets a full (if plain) panel for free.

**State**, the firmware's own fields through `HostApp::State()`:

```json
{"p":{...},"hold":0,"cpu":61,
 "play":1,"rec":0,"cur":5,"lane":0,
 "pat":[0,0,2,1],"next":[-1,-1,3,-1],"mute":4,"rev":[12,3,40,7],
 "kit":"808","voices":5}
```

| Key | Meaning |
|---|---|
| `play`, `rec` | Transport running; recording armed |
| `cur`, `lane` | The panel's step cursor, and the drum lane it's on. The playhead isn't here: it would change every step and keep the stream busy, so it comes from MIDI clock and Start (as built, 2026-12-01). The selected track and page are parameters (`track`, `page`) |
| `pat`, `next` | Each track's playing pattern, and the one queued for the next bar (-1 none) |
| `mute` | A bit per track |
| `rev` | Each track's pattern revision: it counts up on every edit to any of that track's patterns, so the Pi knows when to fetch |

### The host protocol: pattern data (the firmware's commands)

Under the range the SDK leaves to the firmware, `20`–`3E`, replies `60`–`7E`:

| Command | Request | Reply |
|---|---|---|
| `20` pattern | track, pattern | `60`: `{"t":1,"n":0,"rev":3,"len":16,"s":[[36,100,2,0],[0],...]}`: each step note, velocity, gate (in steps' sixteenths), flags (bit 0 accent, bit 1 tie); `[0]` an empty step. The drum track's note is a bitmask of its eight lanes |
| `21` set step | track, pattern, step, then note, velocity, gate, flags (7-bit each) | `61` with that pattern, as `20` would |
| `22` pattern op | track, pattern, op (0 clear, 1 copy to, 2 shift left, 3 shift right), argument | `61` |
| `23` kits | none | `63`: `{"kits":["808","tape",...],"lanes":["kick","snare",...]}` |
| `24` save | slot | `64`: `{"ok":1}` or an error, after writing the SD card |
| `25` load | slot | `65`, then the state's `rev`s all move |
| `26` transport | 0 stop, 1 play, 2 record off, 3 record on | none: the state says |

A pattern is about 200 bytes of JSON, well within the host's 24 KB queue; all 32
patterns are under 7 KB if the Pi fetches them at once at start-up. The Pi needs only
`20` and `23` to draw; `21`, `22`, `24` and `25` are for `host-js` and tests (and for a
computer editor later, if one is ever wanted). Editing happens on the panel.

**How the Pi stays in step:** on connect, `hello`, then `23`, then `20` for every
track's playing pattern, then `stream 3`, renewed every two seconds. When a state
arrives with a `rev` that has moved, fetch that track's playing pattern again. Nothing
is pushed unasked, so a missed message only costs one fetch.

`host-js` gets a `rodeo-groovebox` module beside `rodeo-demo`'s (the commands and the
state's fields), and the firmware a protocol test in Python like rodeo-demo's
`midi_protocol_test.py`.

### USB MIDI pass-through

The Pi Zero has one USB port for data, the micro-USB OTG one, so the Rodeo and the
keyboard both go on a **powered hub** on it. The screen app opens the keyboard's MIDI
port and forwards what it plays to the Rodeo's MIDI port (ALSA sequencer, about a
millisecond), and redoes it when a keyboard is plugged in later. Doing it in the app,
rather than with a fixed `aconnect`, survives a replug, keeps the Rodeo's own notes
from looping back to it, and lets the screen show what's being played.

Caveats, all accepted for a demo:

- **No USB keyboard until the Pi has booted** (20–40 s). TRS MIDI works at once.
- **No computer on the Rodeo's USB-C** while the Pi has it. TRS out (with `trsout`
  on `all`) carries the notes and clock to a computer's MIDI interface instead.
- **The hub must be powered** if the Rodeo runs on the USB-C, or the Rodeo uses its
  barrel-jack or cell power and the USB-C carries data only.

## The sequencer (on the Rodeo)

### Tracks and sound

The sound is **rodeo-demo's synth and sampler, copied** (as rodeo-phone did), with its
presets and disk mode left out. rodeo-demo isn't touched.

| Track | Sound | Voices | A step holds |
|---|---|---|---|
| 1 drums | A kit from the SD card (rodeo-demo's `/kits/<name>/`, a sample per lane) | 3 | Which of 8 lanes hit (a bitmask), one velocity, accent |
| 2 bass | Synth, mono with glide | 1 | A note, velocity, gate, accent, tie (a tie slides into the next step) |
| 3 lead | Synth, mono with glide | 1 | The same |
| 4 chords | Synth, poly | 3 | A root note and the track's chord shape (triad, seventh, sus, …, a parameter), velocity, gate |

Eight voices in all, as rodeo-demo, split per track so a chord never steals the bass.
rodeo-demo's eight voices cost about 70 % of the CPU; the sequencer adds next to
nothing. Each track has its level, pan and a send to the shared chorus and reverb.

### Patterns and timing

- **16 steps, 8 patterns per track,** 32 patterns in all. Each track switches pattern
  on its own, at the end of the bar (queued, as `next` shows); with the transport
  stopped, at once.
- **A pattern's length** is 1–16 steps, so tracks can run against each other. Cheap,
  and good to look at in the world; drop it if it complicates the panel.
- **Tempo 40–240 BPM, swing** on every second sixteenth, the console's arithmetic
  (`tools/rodeo-console/src/seq.ts`) moved to C++.
- **The clock runs in the audio callback,** counting samples: a step triggers its
  voices in the block it falls in, so timing is good to one 16-frame block (0.33 ms)
  whatever the main loop is doing. The callback hands the MIDI it wants sent (notes,
  clock) to the main loop through a lock-free queue, and the main loop sends it over
  USB; the TRS out it sends itself, a byte a block (`trs_out.h`).
- **Mute** per track. No probability, ratchets, chaining or song mode in this
  iteration: each is a later step if the demo earns it.

### Storage

Patterns and the tracks' sounds live in RAM, and are **saved to the SD card** as one
text file per slot (`/groovebox/1.txt` …), readable and editable on a computer like
rodeo-demo's presets. Saving is a held press on the panel; slot 1 loads at power-up.
Nothing saves by itself, so a performance can't overwrite a good set by accident.

### The panel

Two pot banks and two encoder banks, the set rodeo-demo uses, so it runs on the maintainer's
current Rodeo. Of each kind, the first bank after the Seed is bank 1.

```
Pot bank 1: the page's four sliders     Pot bank 2: the mixer
Pot 1..4  the selected track's page     Pot 5..8  track 1..4 level
          (the four sliders on screen)

Encoder bank 1: play                    Encoder bank 2: the step
E1 turn  track, MAIN, MIXER tap play/stop E5 turn  step; held, nudge   tap  step on/off
E2 turn  tempo; held, swing tap  record E6 turn  note; held, octave   tap  audition
E3 turn  pattern (queued); held, length E7 turn  velocity             tap  accent
         tap mute; hold 1 s clear       E8 turn  gate                 tap  tie
E4 turn  page; held, view  hold 1 s save
```

- **The Main page** (maintainer, 2026-12-06): E1 turned past CHORDS. Its pages hold the
  globals on the four sliders: PLAY (tempo, swing, meter, master) and SETUP (sync,
  MIDI mirror, the send effect, its size). Saved songs and mixes go there next.
- **The mixer** (2026-12-27): E1 turned past MAIN. The four audio inputs join the four
  tracks in the mix, and E4's pages LEVEL, PAN and SEND put that control of the inputs on
  pot bank 1 and of the tracks on pot bank 2. E5 picks a strip (tap: mute), E6, E7 and E8
  are its level, pan and send.
- **Clear and nudge** (2026-12-06): E3 held a second clears the track's pattern, and
  held again while it's still empty brings it back. E5 held and turned moves the
  note at the roll's cursor (in the steps view, the step) a step; in the roll E6
  held and turned moves it a semitone or a drum lane.
- **Gates** go to four bars, and each chord note and drum lane has its own
  (firmware/src/seq.h). **Patterns** go to four bars too (64 steps; the maintainer,
  2026-12-06): one that comes in at a bar starts from its first step, and the
  screen shows the bar the cursor is in.
- **The meter** (4/4, 3/4, 2/4, 6/8, 5/8, 7/8) sets the bar: queued patterns start
  on it, and changing it changes every pattern a bar long to the new bar.
- **Everything survives a reboot:** the Rodeo autosaves to the card a couple of
  seconds after the last edit (firmware/src/store.h).

- **The pages' pots pick up:** when the track or page changes, a pot does nothing
  until it's moved, then jumps in from where it is (rodeo-demo's rule for presets).
  The screen draws each slider's stored value and the pot's position, so the jump is
  never a surprise.
- **Pages per track:** three, as in the prototype: the envelope, the filter, the
  oscillator (or, for drums, the kit: tune, decay, and the selected lane). Each draws
  what its four sliders do.
- **LEDs:** encoder bank 1 flashes on the beat while playing; encoder bank 2 lights
  while recording; the pot banks follow the selected track's level.
- **Steps are entered on the encoders only** (maintainer, 2026-12-01): no button banks.

## The screen (on the Pi)

### Software

| | |
|---|---|
| OS | Raspberry Pi OS Lite, no desktop; the app draws straight to the display (DRM/KMS) |
| Language and graphics | **C++ with raylib**, its `PLATFORM_DRM` build on OpenGL ES 2. Every shape in the prototype is a line, an arc, a polygon outline or text, which raylib draws as is |
| MIDI | RtMidi (MIT): ALSA on the Pi, CoreMIDI on the Mac |
| Audio in | miniaudio (raylib already carries it; public domain or MIT-0): ALSA on the Pi, Core Audio on the Mac. A 1024-point FFT at 48 kHz, ~47 frames a second of spectrum, smoothed |
| Text | A monospace font with an open licence (SIL OFL), loaded as a texture at the sizes used |
| Resolution | **1280×720,** scaled up by the TV. Full HD costs the Pi's GPU too much fill for little gain on line art |
| Starts | A systemd service at boot, with a splash until the Rodeo answers; the root filesystem read-only (overlay) so pulling the Pi's power never corrupts its card |

### Structure

The app is the prototype, split along the same lines:

- `link`: the host protocol client in C++ (a port of `host-js`'s parser and the
  commands above), plus clock and note input. It keeps a `Model` (patterns, parameters,
  transport) that only the link writes.
- `feeds`: the audio analyser, and the note and clock events, queued with the time
  they arrived.
- `world`: the four layers (drums' shapes, bass contours, lead swimmer, chords' moon),
  each fed only by its track's notes, the audio and the model.
- `grid` and `pages`: the sequencer and the selected track's page, read from the model.
- **A fake Rodeo** for development: the prototype's built-in sequence played as notes,
  clock and state, so the look can be tuned with nothing plugged in.

### Developing the look

The same program builds for macOS. On the Mac it runs at full speed in a window,
against the fake Rodeo or a real one plugged into the Mac (CoreMIDI and Core Audio
see the Rodeo exactly as the Pi does). The maintainer tunes the look there and only copies a
build to the Pi to check frame rate. The HTML prototype stays in the repo as the
reference for the look until the raylib version matches it, then it is retired.

### In a browser

The maintainer wants the screen in a browser too, to make testing easier. raylib builds to
WebAssembly with Emscripten (its `PLATFORM_WEB`, WebGL 1, which is GLES2's twin), so
the same source gives a page:

- **First, the fake Rodeo only:** no MIDI or audio, just the look playing its built-in
  sequence. Anyone can open it, and it can sit on the website later.
- **Then a real Rodeo over Web MIDI and the Web Audio input,** through a small
  JavaScript bridge in place of RtMidi and miniaudio's capture (the link and feeds
  sit behind an interface so each build plugs in its own). Web MIDI with SysEx only
  works on `localhost` (5173 and 5174 are the allowed ports) or HTTPS, as for the
  console.
- **The build needs the Emscripten SDK,** a few hundred MB. It runs on a desktop
  machine or in CI.

### On a Pi Zero W

The Zero W is what the maintainer has: one ARMv6 core at 1 GHz, no NEON, 512 MB, and the same
VideoCore IV GPU as the Zero 2 W. The GPU does the drawing, so the line art should
hold its frame rate; the doubt is the one core doing drawing, FFT, MIDI and USB audio
together under Linux. So:

- **Aim for 60 fps, accept a steady 30.** Animation runs on elapsed time, never per
  frame, so 30 looks the same, only less smooth.
- **Keep the CPU's share small:** the FFT at 512 points, about 30 times a second, on a
  thread of its own; MIDI and the link on another; the draw thread never waits on
  either. Draw calls batched (raylib batches lines and shapes per texture).
- **Build on the Pi itself.** Raspberry Pi OS's toolchain targets ARMv6 directly; a
  cross-compiler for it is more fuss than a slow build. raylib is built once; the app
  is small.
- **If it can't keep up,** a Zero 2 W is a drop-in swap: same size, same software, no
  change to this plan.

## Where it lives

```
instruments/rodeo-groovebox/
  docs/RODEO_GROOVEBOX_CONCEPT.md   decisions and the panel, kept current as built
  firmware/                         the Rodeo's firmware (src/, tests/, Makefile)
  screen/                           the screen app: the Pi, the Mac and the browser (src/, CMakeLists.txt, systemd unit, setup script)
  visual-prototype/index.html       the look, until the screen matches it
rodeo-sdk/host-js/src/rodeo-groovebox.ts   the commands and state for host-js
```

## Build order, with what gets checked on the bench

Riskiest first. Each step is usable, or at least answers its question, on its own.

1. **The Pi as host, with no new code.** The Pi on a powered hub with the Rodeo
   running **rodeo-demo** (already 4×4 USB audio and MIDI) and a USB keyboard.
   *Pass:* `arecord` takes the Rodeo's USB in 1/2 for ten minutes with no overruns
   and no clicks in the file; `aconnect` keyboard → Rodeo plays rodeo-demo; both at
   once. The known risk: the Pi Zero's USB controller handles full-speed audio behind a
   high-speed hub less well than most. If that fails, try a full-speed (USB 1.1) hub,
   then fall back to visuals from notes alone.
2. **raylib on the Pi.** The world and the grid ported from the prototype, on the fake
   Rodeo, on the Zero W at 1280×720 over HDMI. *Pass:* a steady 60 fps, or a steady 30,
   with and without 4× multisampling, which is where the line art's smoothness
   comes from and where VideoCore IV may balk.
3. **The sequencer on the host.** Host tests, as rodeo-phone's: steps land on the
   right sample, swing, pattern switches at the bar, the note and clock MIDI it emits,
   ties and gates, voices per track. Then a render through the copied synth.
4. **The firmware on the Rodeo.** The sequencer with rodeo-demo's sound, the panel,
   TRS MIDI in and out, clock in, save and load. *Pass:* it plays a pattern from the
   panel alone; DAW-recorded notes and clock land on the grid (the Mac, over USB).
5. **The link.** Parameters, state and the pattern commands; host-js's module; the
   Python protocol test against the Rodeo. *Pass:* the console shows every parameter;
   every command answers.
6. **The screen on the real Rodeo.** The model fed by the link, the world by notes,
   clock and audio, the pages by the state. *Pass:* hits on screen line up with what's
   heard (filmed at 240 fps beside OUT 1/2's waveform, if it looks off); turning a pot
   moves its slider with no visible lag.
7. **Pass-through and finish.** The keyboard forwarded and recorded, the boot service
   and the read-only filesystem.
8. **The browser build.** The fake Rodeo first, then Web MIDI and audio. It can come
   as soon as step 2's port exists; it doesn't wait on the Pi.

## Bench results

**Step 1, the Pi as host (2026-12-01, the Rodeo plugged straight into the Pi Zero W's
OTG port, no hub yet).** Raspberry Pi OS 13, 32-bit, on the Pi's own `dwc_otg` host
driver (the Imager's settings had put the port in gadget mode with the `dwc2` overlay;
with `dwc2` in host mode nothing enumerated either, so that overlay is off). The Rodeo
enumerates as "Rodeo Groovebox", 4×4 audio at 48 kHz 16-bit and MIDI. `arecord`
took its four channels for ten minutes with **0 overruns** and no USB errors while the
sequencer played; the sequencer's notes on channels 1–4 and its clock arrive, and a
transport command from the Pi starts it. A charge-only A-to-C cable cost an hour:
check the cable first when nothing enumerates. Still to try: the same through a hub,
with a USB keyboard.

**Step 2, raylib on the Pi (2026-12-01).** `instruments/rodeo-groovebox/screen`,
raylib 5.5 for DRM and OpenGL ES 2, drawing the demo at the display's own 1024×600:
**60 fps** (a rare 32 ms frame); with 4× multisampling 20 fps; at 1280×720 30 fps. The
limit was the CPU, not the GPU: raylib's shape calls cost about 20 µs each on the one
ARMv6 core, 28 ms a frame. All shapes now go into one triangle buffer drawn with one
call, and text stays raylib's: about 10 ms a frame in all. So: no multisampling, and
the display's native mode.

## Answered (maintainer, 2026-12-01)

1. **Pi:** the Zero W on hand (see "On a Pi Zero W").
2. **Step entry:** encoders only.
3. **The drum track:** eight lanes in one row per step, as planned; try it and see.
4. **USB audio:** the mix on 1/2 is enough.
5. **A browser build:** yes, if it can; it makes testing easier.

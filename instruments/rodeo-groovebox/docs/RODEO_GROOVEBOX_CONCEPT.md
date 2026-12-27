---
title: "rodeo-groovebox — the instrument as built"
tags: [rodeo, rodeo-groovebox, instrument, rev-b, sequencer, firmware]
status: firmware runs on the maintainer's Rev B (2026-12-01), checked with the browser screen; the Pi's screen not started
created: 2026-12-01
updated: 2026-12-07
---

# rodeo-groovebox — the instrument as built

The plan, with the reasoning, is
[`planning/RODEO_GROOVEBOX_PLAN.md`](../../../planning/RODEO_GROOVEBOX_PLAN.md). This
page is what the firmware does now, and how to try it.

## Where it stands

| Piece | State |
|---|---|
| Sequencer (`firmware/src/seq.*`) | Built; 30 host checks pass (`tests/seq_test.cpp`) |
| Sound: rodeo-demo's synth as four engines (`synth.*`, `sound.*`) | Built; the render test passes (`tests/render_test.cpp`): the mix at about −19 dBFS RMS, peaks near 0.75, every track sounding, no NaN under random settings |
| Panel, TRS MIDI, clock in and out, the host protocol, save and load | Built (181 KB); on the maintainer's Rev B 2026-12-01 the starter patterns played, the pots, E1-E3 and, with the browser screen, the step editing tested well |
| `tools/protocol_test.py` | Written; needs a Rodeo |
| The screen, in a browser (`screen-web/`) | Built 2026-12-01: the approved look drawn from the Rodeo over Web MIDI; checked in headless Chrome against a fake Rodeo |
| The Pi's screen (`screen/`) | raylib, live from the Rodeo over ALSA MIDI (the demo when none is plugged in): 60 fps at 1024×600 on a Pi Zero W, started at boot by `screen/groovebox-screen.service` (2026-12-01). Since 2026-12-05 the world also follows the Rodeo's USB audio mix, the screen shows a splash from power-on until the Rodeo answers, and the Pi's root is read-only (below). Not yet: the keyboard pass-through |

## The tracks

| Track | Sound | Voices | MIDI channel out |
|---|---|---|---|
| 1 drums | A kit from the SD card: `/kits/<name>/`, its first eight files by name are lanes 1–8 (notes 36–43) | 3 | 1 |
| 2 bass | The synth, mono with glide; a ladder filter | 1 | 2 |
| 3 lead | The synth, mono with glide | 1 | 3 |
| 4 chords | The synth; each step holds up to three notes of its own | 3 | 4 |

With no saved slot on the card, the starter patterns play: the visual prototype's
sequence. They assume the kit's first four files are kick, snare, closed hat and open
hat.

## The panel

Two pot banks and two encoder banks, as rodeo-demo. Of each kind, the first after the
Seed is bank 1.

```
Pot bank 1: the page's four sliders     Pot bank 2: the mixer
Pot 1..4  the selected track's page     Pot 5..8  track 1..4 level

Encoder bank 1: play                     Encoder bank 2: the step
E1 turn  track          tap  play/stop   E5 turn  step; held, length  tap  step on/off
E2 turn  tempo; held, swing  tap record  E6 turn  note (drums: lane); held, octave
E3 turn  pattern (queued)    tap mute                                  tap  audition
E4 turn  page; held, view  hold 1 s  save  E7 turn  velocity              tap  accent
                                         E8 turn  gate                  tap  tie
```

| Track | Page 1 | Page 2 | Page 3 | Page 4 |
|---|---|---|---|---|
| drums | KIT: kit, tune, decay, level | FILTER: cutoff, resonance, envelope, drive | FILTER ENV | LFO |
| bass, lead | ENVELOPE: attack, decay, sustain, release | FILTER: cutoff, resonance, envelope, drive | FILTER ENV | OSC: shape, detune, octave, glide |
| chords | the same | the same | FILTER ENV | OSC: shape, detune, octave, chord |

Every track's **FILTER ENV** page is the filter's own envelope: ATTACK, DECAY,
SUSTAIN and RELEASE; FILTER's ENV sets how far it opens the filter (up to 5
octaves). Its defaults are how the filter moved before it had a page (the amp's
attack and release, a 400 ms decay to a quarter). The drums' sends are on MIX.

Bass and lead have a second oscillator on page 5, **OSC 2**: SHAPE (off, saw,
square, pulse, triangle, sine), PITCH (±24 semitones from the first), FINE (±50
cents) and LEVEL (at the top, as loud as the first; the two come down together, so
the track keeps about its loudness). It plays on top of the OSC page's shape, its
detuned pair and sub, through the same filter and envelopes; off, the track sounds
as it did before. The chords have no OSC 2 page. On the board it costs about 1 to 2 %
of the audio block per track while a note sounds (sine the most).

Then **ARP** (below), and each track's LFO, FX and MIX.

Each synth track (bass, lead, chords) has an **ARP** page after OSC (and OSC 2): MODE (off, up,
down, up-down, down-up, random, order), RATE (1/32, 1/16T, 1/16, 1/8T, 1/8, 1/4T,
1/4, locked to the tempo and swung with the steps), OCTAVES (1–4) and GATE (5–100 %
of the rate, then legato). With it on, a step's notes play one at a time at the rate
for as long as the step's gate lasts, instead of together: no keyboard needed, the
pattern holds the keys. A new step starts the arpeggio again from its first note; a
tie carries it on, in its place, with the next step's notes. An accented step accents
its first note. A bass or lead step takes up to three notes in the roll, as a chord
step does, and E7 and E8 there set the cursor's note's velocity and gate; with the arp
off, those tracks play a step's first note only. A single note arpeggiates over the
octaves. MIDI out carries the notes as played.

Every track has a last page, **LFO**: destination (off, cutoff ±3 octaves, pitch ±1
octave (the drums' tune), level, pan), shape (sine, triangle, saw, square, random),
rate locked to the tempo (1/32 note to 8 bars; it starts its cycle on Play) and depth.
The screens draw two cycles of it with a dot where it is.

And then **FX**, an effect on the track before its level, pan and reverb send: TYPE
(off, delay, chorus, phaser), then for a delay TIME (1/32 note to 2 bars, a detent at
each division, as the LFO's rate) and FEEDBK, for a chorus or phaser RATE (0.05 to
5 Hz) and DEPTH, and MIX. The reverb stays one, shared, on each track's send.

The last page, **MIX**: LEVEL, PAN, SEND (to the shared reverb) and SIZE (the reverb's,
shared by every track). The screens draw the track in the stereo field and its
reverb tail.

CPU, measured on the Rodeo with one type on all four tracks while the starter
patterns play (2026-12-05): none about 64 %, delay 80 %, chorus 85 %, phaser 76 %. If
the average passes 95 % the effects are skipped until it's under 80 % again, so the
Rodeo stays reachable.

- **Bars:** the Main page's PLAY has BARS (1–4): turning it sets every pattern to
  that many bars of the time signature (four: 64 steps in 4/4, 48 in 3/4 and 6/8,
  56 in 7/8). A new pattern is BARS long; changing the time signature takes
  patterns a whole number of bars long (up to four) with it. Held, E3 sets one
  pattern's length a step at a time. The steps view and the roll always fill their
  width with the longest pattern playing, 64 narrow steps or 8 wide ones, the bars
  numbered and the beats and bars spaced apart, so the tracks line up in time.
  Main's pages: PLAY (tempo, swing, meter, bars), SETUP (master, the send effect,
  sync, MIDI out), OUTPUT (where else the sound goes: HDMI on the Pi screen, the speaker or headphones in the phone app).

- **The audio inputs:** IN 1 to 4 on the back go into the mix beside the tracks, each
  with a level, a pan, a send to the shared chorus and reverb, and a mute, saved with
  the song. They start down (an open jack is only noise) and panned apart in pairs, 1
  and 3 left, 2 and 4 right, so a stereo cable is a stereo pair; for a mono source, turn
  its pan to the middle. They're line level: a level of 71 % is unity, the top 6 dB more.
  IN 3/4 can take a rare bad sample while a computer plays into OUT 3/4
  (`rodeo-sdk/common/audio_4x4.cpp`); the groovebox itself plays nothing there.
- **The mixer:** E1 turned past MAIN. A strip for each input, each track and the master,
  with meters. E4's pages are LEVEL, PAN and SEND: pots 1–4 are that control of IN 1–4,
  pots 5–8 the four tracks'. Encoder bank 2 works one strip: E5 picks it and its tap
  mutes it, E6 its level, E7 its pan (tap: the middle), E8 its send (tap: none); held,
  they turn finer. The meters are before the levels, and an input that reaches full scale
  says CLIP. The phone app has the same mixer.

- **The piano roll:** hold E4 and turn to switch the screen between the steps and a
  piano roll of the selected track: pitch up the side, each note as long as its gate,
  ties running on; the drum track a row per lane. The world squashes up to give the
  roll the height, and the other tracks shrink to strips. In the roll the encoders are
  an X/Y cursor: **E5 the step, E6 the row** (a note, or a drum lane), **E5's tap puts
  a note in that cell or takes it out**, E6's tap plays it, **E7 sets the velocity of
  the note under the cursor** (each chord note and drum lane has its own), E8 the
  step's gate. In the steps view E7 moves every note of the step together.
- **Each track remembers its page:** E4 changes the selected track's page only. V on the screen's keyboard switches the view too.
- **Chord steps hold their own notes,** three at most, each added or removed in the
  roll. The chord shape (OSC page) is the quick way in: tapping an empty chord step in
  the steps view, or recording a key, fills in the shape's notes; E6 in the steps view
  moves all of a step's notes together.
- **The page's pots pick up:** after the track or page changes, a pot does nothing
  until it's moved.
- **A new step** takes the last note turned on that track (E6). Turning E6 on an empty
  step turns it on.
- **Recording:** tap E2, then play: keys on TRS or USB MIDI go to the nearest step of
  the selected track's pattern while it plays (the drum track: notes 36–43 are the
  lanes).
- **Save:** hold E4 for a second: slot 1, `/groovebox/1.txt` on the card, which loads
  at power-up. The file is text; `src/store.h` describes it.
- **LEDs:** encoder bank 1 flashes on the beat; encoder bank 2 is bright while
  recording; the pot banks light while notes sound.

MIDI in: notes play the selected track; CCs 20–23 are the page's four sliders; 120 and
123 stop every note. With the `sync` parameter on (`midi`), MIDI clock, Start and Stop
run the sequencer instead of its tempo.

## Over USB

- **Audio:** the 4×4 UAC1 device rodeo-demo is, 48 kHz, 16-bit: the mix on USB in 1/2;
  what the computer plays comes out of OUT 3/4. USB product "Rodeo Groovebox",
  development IDs `1209:0007`.
- **MIDI out:** every note the sequencer plays (channel = track) and MIDI clock, Start
  and Stop. The TRS jack's out is the
  `trsout` parameter (MIDI OUT on Main's SETUP page): `off`, `clock` (clock,
  Start and Stop, to sync a drum machine or a sequencer) or `all` (the notes too).
  It's timed by the audio, so it's as steady with a computer plugged in as without.
  Clock runs while stopped as well. With `sync` on, it passes the incoming clock on.
- **The host protocol:** the SDK's, with its parameters in `params.h` (40 ids a track,
  globals from 160, the audio inputs from 180) and the commands in `src/remote.h`: a pattern, set a step, clear,
  copy, shift or set a length, the kits, save, load, play and stop, record, the meters.
  `tools/rodeo-console` shows and sets every parameter with no changes.

## Building, flashing and checking it (on the Mac)

```sh
cd instruments/rodeo-groovebox/firmware
make -C tests test   # the sequencer and the sound, on the Mac: no board
make flash           # build, reboot the Rodeo into its bootloader, flash, then the protocol test
```

`make flash` is the SDK's (`rodeo-sdk/docs/guides/flashing.mdx`) and ends by running
`tools/protocol_test.py` (`pip3 install mido python-rtmidi`). Then, by hand:

1. **The serial port:** `s` prints the state. Check it lists 2 pot banks and 2 encoder
   banks, the card mounted and the kit loaded.
2. **Tap E1:** the starter patterns play on OUT 1/2. Turn pots 5–8: each track's level.
3. **E1 to the bass, E4 to FILTER,** pots 1–4: the cutoff and resonance move.
4. **E5 and E6:** move to an empty step and turn E6: a new note joins the bassline.
   E7 and E8 change its velocity and gate; tap E8 for a tie (a slide into the next note).
5. **Record:** tap E2, play a keyboard on the TRS jack: the notes land on the steps.
6. **Save:** hold E4 for a second, power off and on: it comes back as it was.
7. **The inputs:** play something into IN 1/2, turn E1 to the mixer: its meters move with
   the levels down. Turn pots 1 and 2 up: it joins the mix on OUT 1/2. The same on IN 3/4
   with pots 3 and 4. E8 on one of its strips: it's in the reverb.
8. **MIDI out:** in a DAW (or `protocol_test.py --watch`), the Rodeo's MIDI port
   shows notes on channels 1–4 and clock at the tempo.

## The screen in a browser

```sh
instruments/rodeo-groovebox/screen-web/serve.sh   # then http://localhost:5174 in Chrome
```

With the Rodeo plugged into the Mac, Chrome asks once for MIDI, then the top right says
LIVE: the real patterns, the playhead from MIDI clock, the step cursor, the selected
track's page and its four values, mutes, the queued pattern and REC. Without a Rodeo
it plays the prototype's demo (DEMO). Keys: space plays and stops, 1–4 select a
track, Tab the next page, R record.

To watch for: CPU (the serial `s`; rodeo-demo's eight voices were about 70 %), and USB
underruns while the card saves.

## The screen on the Pi

`screen/` runs on a Raspberry Pi Zero W (its address is `GROOVEBOX_PI` in `local.env`), built there, started at
boot by `groovebox-screen.service`. Never open the Rodeo's serial port from the Pi:
a `B` on it reboots the Rodeo to its bootloader.

- **The world follows the sound as well as the notes** (`screen/src/audio.h`): a
  thread captures the Rodeo's USB audio (the card named Groovebox or Rodeo; inputs 1
  and 2 are the mix), and 60 times a second measures the level and six bands. The
  highs light and quicken the stars, the lows lift the hills (a kick punches them),
  the mids roll and ripple them, and the level makes the moon glow. Each measure is
  taken against its own last few seconds (the world moves with what changes), then
  scaled by how loud the mix is: calmer when it's turned down, still when silent.
  The note hits follow the levels too: each track's shapes are as strong as its
  level pot and the master make it, and a muted or silent track fires none. Only
  the idle motion (twinkling, the moon's rings turning) never stops. Without the card, or unplugged, the world runs on the notes alone,
  and the thread looks for the card again every two seconds. It costs about 6 % of
  the Zero W's core, at a lower priority than the drawing: 60 fps either way
  (2026-12-05).
- **The splash:** from power-on, Plymouth shows the screen's own splash (rendered
  by the app, `SPLASH_SHOT`); the app takes it over and keeps it up until the
  Rodeo's state arrives, then fades into the world, or into the demo after 12 s
  with no Rodeo. The service waits for nothing but Plymouth (not the network).
- **Read-only root:** the root is an overlay in RAM and `/boot` is mounted read-only,
  so pulling the power can't corrupt the card. Nothing the screen does needs to
  persist (it saves nothing; the Rodeo keeps the patterns), and nothing written on
  the Pi survives a reboot, logs included.
- **Updating it:** `screen/pi-update.sh`, from a machine with this checkout and the
  Pi's key. It builds the screen there (`screen/pi-build.sh` cross-compiles for the
  Zero W's ARMv6) and never on the Pi. `--test` runs the new screen from the Pi's RAM
  until the next reboot. Without options it also writes it to the card, under the
  overlay, with no reboot. When the service, the splash or the boot setup changed, or
  with `--full`, it turns the overlay off, reboots, installs everything, turns the
  overlay back on and reboots, checking each step. `--stay-rw` stops before that
  last step; run it again without to protect the card.


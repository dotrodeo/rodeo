# Rev B bring-up: bench tests still to run

**Status: written 2026-12-04, none run yet.** Milestone 1 of
[`REV_B_PLAN.md`](REV_B_PLAN.md#milestone-1-bring-up) passed every board in the setups
tried so far. These are the setups it lists as not yet tried, as a checklist to work
through at the bench. Each test says what to set up, what to do, what to write down and
what counts as a pass. When one is done, put the result in the Milestone 1 table (the
row named in brackets) the way earlier results are written, and tick it here.

| | Test | Bring-up row | Needs |
|---|---|---|---|
| [ ] | [1. Chain with breaks](#1-chain-with-breaks) | 05 `sat_chain` | 3+ flashed satellites, one unflashed or spare satellite |
| [ ] | [2. Chain with 5 or more satellites](#2-chain-with-5-or-more-satellites) | 05 `sat_chain` | 5+ flashed satellites, chain cables, a multimeter |
| [ ] | [3. Chain with button boards](#3-chain-with-button-boards) | 05 `sat_chain` | a button bank (and single boards, once made), a 5 V bench supply |
| [ ] | [4. OLED and I²C taps](#4-oled-and-ic-taps) | 06 `oled_i2c` | a 128×64 SSD130x on I²C, a cell, four tap cables (150 mm and the longest) |
| [ ] | [5. USB audio on Windows, Linux and Android](#5-usb-audio-on-windows-linux-and-android) | 10 `usb_audio` | a Windows PC, a Linux machine, an Android phone with USB-C, loop cables |
| [ ] | [6. SD speed on a modern card](#6-sd-speed-on-a-modern-card) | 07 `sd_card` | a current SDHC card (FAT32), ideally two brands |

**Common setup.** Rev B motherboard on the USB-C power board, with a cell unless a test
says otherwise. Flash each example with `make flash` in its folder (the `flash-rodeo`
skill). Every example prints to its USB serial port (`screen /dev/cu.usbmodem* 115200`);
`B` reboots into the bootloader for the next flash. Write down the git commit you
flashed, so a result can be traced to the firmware that produced it.

---

## 1. Chain with breaks

What's untried: a fault *inside* a ring of several satellites. Unplugging the last
satellite has worked (the pot bank recovered with 7 bad scans), but that is the easy
case. The contract
([§5](../hardware/rodeo-motherboard/docs/RODEO_SATELLITE_CHAIN_CONTRACT.md#51-recovery))
has two different ones:

* **A cable pulled mid-chain.** The satellite before the gap sees `PRESENT` go high and
  closes the ring itself. The Seed should just rediscover a shorter chain (§5.1).
* **A dead satellite mid-chain.** It still pulls `PRESENT` low on the board before it,
  so nothing closes the ring. The Seed has to *find* the break with `CLOSE_RING_HERE`,
  keep scanning the satellites before it, and retry the whole ring every 2 s (§5.2).
  This path has only run in the host tests.

**Setup.** `rodeo-sdk/examples/sat_chain`. A ring of at least three flashed satellites
(say pot bank, encoder bank, pot bank), so there is a "middle". For the dead-satellite
cases, one satellite that won't answer: an unflashed board is best; a board flashed with
the debug build (`make DEBUG=1`) is not a substitute, since it still passes frames
between prints.

**Steps.**

- [ ] **Baseline.** Power up the full ring. Note the state line, satellite count, kinds
  in order, reply length, and good/bad scans after 1 minute.
- [ ] **Pull a cable mid-chain while running** (between satellites 1 and 2). Watch the
  state lines until they settle. Then plug it back in.
- [ ] Repeat between the last two satellites, and between the motherboard and
  satellite 1 (0 satellites reachable: note what state it settles in).
- [ ] **Power up with the cable already out**, then plug it in while running.
- [ ] **Dead satellite in the middle.** Put the unflashed board at position 2. Power up.
  Then swap it for a flashed board with the power off, and power up again.
- [ ] **Dead satellite added while running.** With a working ring scanning, plug the
  unflashed board onto the end. Expect the same broken state as above, at the end.
- [ ] **Fix it while running.** With the ring broken at the dead board, flash it in
  place (WCH-LinkE or the Pico) without stopping the Seed, and time how long until
  `scanning` with every satellite.
- [ ] **Controls while broken.** In each broken state, turn and press the controls on
  the satellites before the break: their values and LEDs should still follow.

**Record, for each step:** the state names in the order they appeared (`discovering`,
`finding the break`, `broken, scanning up to it`, `scanning`), the satellite count in
each, whether `(broken)` was shown, bad scans added by the event, and seconds to
recover. Anything stuck in `finding the break` for more than a few seconds is a finding.

**Pass.**

* A pulled cable: the chain settles in `scanning` with the satellites before the gap,
  not in `broken`. Plugging it back restores the full ring within a few seconds,
  kinds in the original order.
* A dead satellite at position *k*: the state settles in `broken, scanning up to it`
  with *k* − 1 satellites, and those satellites' controls and LEDs keep working.
* Flashing it in place: the 2 s retry restores the full ring without a reset.
* No state where the Seed stops scanning the satellites it can reach, and no reboot.

---

## 2. Chain with 5 or more satellites

What's untried: anything past the four-satellite ring that ran `examples/host` on
2026-11-09. Five or more tests the ring time, the satellites' pass-through lag adding
up, and the voltage at the end of the chain.

**Setup.** `sat_chain`. As many flashed satellites as there are (at least five; all of
them if more). Mix kinds. Cell fitted; the motherboard's chain feed as usual.

**Steps.**

- [ ] Power up with five. Leave it 2 minutes untouched, then note good and bad scans.
- [ ] Sweep every pot end to end, turn and press every encoder both ways, and press
  every button, one satellite at a time. Watch each one's line and its LED.
- [ ] Add satellites one at a time (power off to add) up to every one you have, and
  repeat the 2-minute count at each size.
- [ ] With the most satellites: measure the chain's 3V3 at the motherboard's chain
  connector and at the **last** satellite's 3V3 pin, with LEDs at their brightest
  (pots at the top, encoders turned up).
- [ ] With the most satellites, run `examples/host` and open the console
  (`test-console-on-rodeo` skill): every satellite in the chain view with live readings.
- [ ] With the most satellites, run `instruments/rodeo-demo` and play it for a few
  minutes while turning controls: no audio dropouts, nothing missed.
- [ ] Optional, as a headroom check: the same chain **on USB power alone, no cell**,
  from a computer and from a phone. Measure the last satellite's 3V3 again.

**Record:** the chain in order (kind of each), total slots, last reply length, good and
bad scans per 2 minutes at each size (good scans ÷ 120 is the scan rate), the two
voltages, and any control or LED that misbehaved and where it sat in the chain.

**Pass.**

* Every satellite discovered in order with the right kind and firmware version.
* Every reply is 4 + 4 × (total slots) bytes: with four-slot banks, 4 + 16 × satellites.
* 0 bad scans over 2 minutes at every size.
* Every control reads its full range and every LED follows, at every position.
* The last satellite's 3V3 is well above the 2.7 V floor (the contract's budget expects
  only tens of mV of drop for a chain this short; more than 0.2 V is worth a look).

---

## 3. Chain with button boards

What's untried: kind 7 (button bank) and the single boards (kinds 1–3: single pot,
single button, single encoder) on the chain. None of them had been made when
Milestone 1 was written; run whatever exists, and come back for the rest.

**Setup.** Each board first on its own with the satellite's debug build and the
WCH-LinkE or the Pico (`rodeo-satellite/README.md`, "Bring-up"): it prints the ID
reading and kind. Then flash the normal build and put it in a ring with
`sat_chain`. For the button bank's aux test: a 5 V bench supply on `AUX_5V` (J3
pin 1), since Rev B's motherboard doesn't bring 5 V to a connector.

**Steps, button bank.**

- [ ] Debug build alone: ID reading and kind. Press each button 20 times, counting.
- [ ] In a ring with one other satellite, at position 1 and then last.
- [ ] Hold each button: its LED goes white. Release and press repeatedly: red, green,
  blue, off, in that order. Check the colours are those colours (the WS2812B's
  colour order).
- [ ] Press each button 20 times quickly, then slowly; compare the listing's `x` count.
- [ ] Hold two and then all four at once: all white, all read as held.
- [ ] Brightness on chain power, then with 5 V on `AUX_5V`: the brightness cap lifts and
  the colours stay true. Measure the chain's 3V3 at the bank with all four white,
  on chain power.
- [ ] With the most satellites from test 2 plus the button bank, at the end of the chain.

**Steps, single boards** (each one, when made).

- [ ] Debug build alone: ID reading and kind.
- [ ] In a ring: single pot, its LED follows the pot; single encoder, its LED follows
  the turns and a push toggles slow blink, and both directions count the right way;
  single button, its LED lights while held and the press count matches.

**Record:** each board's ID reading (expected: button bank ≈475 counts, single button
≈137, single encoder 204, single pot ≈68, of 1023), kind, any fault code
in the listing, press counts against your count, colour order, the 3V3 reading, and the
position in the ring.

**Pass.** Each board is discovered as its kind with no fault; press counts match
exactly (no missed or double presses); LEDs show the right colours in the right order;
the bank's aux brightness works without breaking the chain; 0 bad scans over 2 minutes
in each ring.

---

## 4. OLED and I²C taps

What's untried: the whole of bring-up 06. It is written but has never run on Rev B.

**Setup.** `rodeo-sdk/examples/oled_i2c`. A 128×64 SSD130x OLED on I²C (address 0x3C).
A cell fitted, since the MAX17048 gauge is powered from it. (The gauge reads 0 V on
this board, probably damaged, but it still answers on I²C, and the test only reads its
VERSION register.) Tap cables in all four taps.

**Steps.**

- [ ] OLED on tap 1 with 150 mm cables on all four taps. Power up and read the scan:
  0x36 and 0x3C should both answer.
- [ ] The OLED shows what was found, the bus speed and frames/s, with a bar sweeping
  every frame. Leave it through at least three 100 ↔ 400 kHz switches (10 s each).
- [ ] Move the OLED to taps 2, 3 and 4 in turn (power off to move; `R` rescans).
- [ ] Swap the four cables for the longest you'd ship (the hardware notes put the limit
  near 4 × 500 mm) and repeat the speed cycles.
- [ ] Optional: scope SDA or SCL on a tap at 400 kHz with the long cables and measure
  the rise time (the notes' capacitance figures are estimates; 300 ns is fast mode's
  limit).
- [ ] Optional: a second I²C device on another tap, to check the scan lists it.

**Record:** the scan list, frames/s at 100 and 400 kHz, gauge reads and bad reads at
each speed, which tap the OLED was on, the cable lengths, and the rise time if
measured.

**Pass.** The scan finds 0x36 and 0x3C on every tap; the OLED draws with the bar moving
at both speeds; 0 bad gauge reads at both speeds with the 150 mm cables; with the long
cables, 0 bad at 100 kHz (bad reads at 400 kHz there are a result, not a failure: they
say long cables need 100 kHz or stiffer pull-ups).

---

## 5. USB audio on Windows, Linux and Android

What's untried: everything but macOS and iPhone. The risks the plan names are Windows'
UAC1 driver with four non-predefined channels, the 89 % periodic load at 24-bit, and
Linux, which nobody has tried.

**Setup.** `rodeo-sdk/examples/usb_audio`, built the default way (16-bit, the USB-C).
The jack board with loop cables (output *n* to input *n*). A recorder that can take
four channels at 48 kHz: a DAW, or the command-line tools below. On each machine, plug
straight into a port on the computer first, then try behind a hub.

The serial port drives it: `t` sends test tones (250/500/1000/2000 Hz on channels 1–4
at −12 dBFS), `l` returns what the computer plays, `c` records inputs 1–4, and `s`
prints the counters (underruns, overruns, packets).

**Steps, on each of Windows and Linux.**

- [ ] Plug in. It appears as "Rodeo 4x4" with no driver to install, with 4 channels
  out and 4 in at 48 kHz, 16-bit. Also check MIDI (a port appears; a note sent comes
  back) and the serial port.
  - Windows: Sound settings → the device's properties → Advanced; Device Manager shows
    no warning.
  - Linux: `arecord -l`, `aplay -l`, `cat /proc/asound/<card>/stream0`, and
    `dmesg | tail -30` after plugging in.
- [ ] `t`, then record 10 s on all four channels. Each channel has its own tone at
  −12 dBFS.
  - Linux: `arecord -D hw:<card>,0 -c 4 -r 48000 -f S16_LE -d 10 tones.wav`
- [ ] Play to each channel in turn with `c` and the loop cables: what's played on
  channel *n* comes back on channel *n* only.
  - Linux: `speaker-test -D hw:<card>,0 -c 4 -r 48000 -F S16_LE -t sine`
- [ ] `l`, then play a test signal on all four channels while recording all four for
  **10 minutes**. Then `s`.
- [ ] Unplug and replug three times while streaming; the stream comes back each time.
- [ ] Optional: build with `make AUDIO_BITS=24`, direct port only, and repeat the
  tone and loopback checks (24-bit is 89 % of the full-speed periodic budget).
- [ ] Optional, same session: disk mode (`examples/usb_storage`) and USB-MIDI
  (`examples/usb_midi_cdc`) are also untried on Windows and Linux; a file copied to
  the card should read back with a matching CRC-32 after eject.

**Steps, on Android** (USB-C, no cell fitted first, then with one).

- [ ] Plug in. Does the Rodeo run from the phone's power alone? Does Android list it as
  a USB audio device? (`adb shell dumpsys media.audio_flinger` shows the USB device
  and its channel masks, if adb is handy.)
- [ ] Play audio from the phone: it comes out of outputs 1/2.
- [ ] With `t`, record from it in an app that can pick the USB input. How many channels
  does Android offer? Do the right tones arrive on them?
- [ ] Note the satellites on the chain and whether anything browned out.

**Record, per OS:** OS and version, computer or phone model, direct or hub, what the
system shows for the device (name, channels, format), tones per channel and their
levels, the loopback result, `s`'s counters after 10 minutes, replug behaviour, and
for Android, whether phone power alone was enough and how many channels it exposed.

**Pass, Windows and Linux.**

* Enumerates driverless with 4 in and 4 out at 48 kHz.
* Tones on the right channels at −12 dBFS (within 0.5 dB).
* Each channel's loopback comes back on that channel only.
* 10 minutes full duplex with no audible glitches, and underruns and overruns only at
  stream start and stop (as on macOS).
* Comes back after every replug.

Channels 3/4's *recorded* signal through the CS4272 is corrupted while its DAC plays
(a known layout fault, `hardware/docs/revisions.md`); judge them against what macOS
showed, not as a new failure.

**Pass, Android.** It plays out of outputs 1/2 and records from the Rodeo. Android may
only expose two channels each way; that is a finding to note, not a failure, since
Android's own support for multichannel USB audio varies by phone.

---

## 6. SD speed on a modern card

What's untried: any card but the 2 GB one, which gave 388 KB/s write and 1.24 MB/s read
against an estimate of 3–5 MB/s through FatFS. A modern card says whether the gap is
the card or the 1-bit path.

**Setup.** `rodeo-sdk/examples/sd_card`. A current SDHC card (16 or 32 GB, A1 or U1
rated or better), formatted FAT32. Cards of 64 GB and up come as exFAT, which libDaisy's
FatFS doesn't read: reformat as FAT32. Two different brands if you have them. Keep the
2 GB card for a back-to-back comparison.

**Steps.**

- [ ] Run it on the modern card: it mounts, lists the root, writes, reads back and
  checks 4 MiB, and prints PASS. `R` runs it again; run it three times.
- [ ] Same on the second card, then the old 2 GB card, on the same firmware.
- [ ] Optional: in disk mode (`examples/usb_storage`), copy a large file (~50 MB) from
  the computer to the modern card and time it, for the "about a minute for 64 MB"
  estimate.

**Record:** each card's brand, size, rating, and file system; write and read KB/s for
each of the three runs; PASS or FAIL; the disk-mode copy time if done.

**Pass.** PASS every run on every card. For speed there's no fixed bar: it's a
measurement. If the modern card reads at 3 MB/s or more, the old card was the limit and
the estimate holds. If it is still near 1.2 MB/s, the limit is in the 1-bit driver path
(clock or FatFS's chunking) and is worth its own look before samples stream from the
card.

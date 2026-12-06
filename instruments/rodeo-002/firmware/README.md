# rodeo-002 — firmware

Instance firmware for rodeo-002. **The instrument (`synth/`) runs on Rev B**, built on
the Rev B SDK in [`rodeo-sdk/`](../../../rodeo-sdk/) (v6.0.0 onwards). The last Rev A
build is the `rodeo-002/v5.0.0` tag. The two benchmarks are Seed-only programs measured
on Rev A, and still build on the frozen **Rev A SDK** in
[`rev-a/rodeo-sdk/`](../../../rev-a/rodeo-sdk/).

| App | What it is |
|---|---|
| `common/` | **Shared code**, header-only and host-compilable: the voice engines (`engines.h`), the voices and allocation (`voice.h`), what a patch holds (`patch.h`), how a patch is stored and the factory bank (`preset.h`, `factory_presets.h`), the measured costs behind the voice cap (`cost_model.h`), the four texture-chain slots (`fx_*.h`), the chain (`texture_chain.h`) and helpers (`dsp_util.h`) — plus `app.mk`, the build rules every app includes. |
| `tests/` | Host-side GoogleTest for `common/`, against the real vendored DaisySP: every effect type at every corner must stay finite, bounded, quiet after the input stops, transparent at zero, and audible at full; plus a fuzz test that twiddles the whole chain at random. `make test`. |
| `synth/` | **The instrument, on Rev B.** MIDI in (TRS and USB) → voices → texture chain → audio out, with the panel (16 pots and 6 encoders on the satellite chain, the OLED) and polyphony capped from the measured cost model. Every panel parameter is also on MIDI CC. |
| `bench_voices/` | CPU benchmark: the cost of every effect type, then voices per engine with the worst-case chain running. |
| `bench_space/` | Space-slot profiler (~40 s): splits Space's cost into ReverbSc, shimmer, pre-delay, grain engine (cost per grain) and running-at-mix-0, to decide which optimisation pays. |

## Building

Same toolchain as the SDK (see [`rodeo-sdk/README.md`](../../../rodeo-sdk/README.md)):
the official Arm GNU Toolchain with newlib, `GCC_PATH` in `rodeo-sdk/config.mk` (and
`rev-a/rodeo-sdk/config.mk` for the benchmarks), and the submodules initialised.

```bash
cd instruments/rodeo-002/firmware/synth
make              # for Rev B's USB-C (make RODEO_USB=fs: the Seed's micro-USB)
make flash        # build, into the bootloader over the serial port, flash over the USB-C
```

The instrument runs under the Daisy bootloader (`APP_TYPE = BOOT_SRAM`): the Seed's 128 KB
internal flash is too small for it, so the bootloader copies the program from QSPI into SRAM
at boot. Rev B's bootloader takes DFU on the USB-C; installing it is the SDK's
`make program-boot`, once (see the SDK README). `make flash` is the SDK's `tools/flash.sh`:
it sends `B` to the firmware's serial port, which reboots it into the bootloader, then
flashes. `common/app.mk` still wipes the build whenever `APP_TYPE` changes, because a
bootloader build flashed as a plain one overwrites the bootloader and crashes silently at
boot (it happened on Rev A on 2026-09-21).

The benchmarks (`bench_voices`, `bench_space`) build on the Rev A SDK and flash with
`make program-dfu`, parking the bootloader first: tap RESET, and while the LED is pulsing
slowly, tap BOOT once.

## `bench_voices` — what it measures and how to read it

**First, the FX pass (~40 s).** Four cheap voices supply signal. Every
texture-chain slot is bypassed — which costs nothing — except the one under
test, pushed to its most expensive settings (full amount; for Space, long dense
pitched grains with feedback). Each effect type's cost is its load over the
all-bypassed baseline:

```
FX,slot,type,avg_pct,max_pct,cost_pct
```

Then the most expensive type from each slot runs all at once: **the worst-case
chain**.

**Then the engine sweep**: for each candidate engine it holds a sustained chord
at a rising voice count and reports audio-callback load, twice — voices alone,
then voices plus **the worst-case chain measured above**. These are the real effects from `../common`, so the voice
counts are the ones the instrument will get.

The voice under test is the rodeo-002 voice from the control map: one engine →
`Svf` low-pass → amp ADSR, with a block-rate filter ADSR.

Output is CSV over the serial log at 115200. Each step announces itself first,
so if the board ever does wedge, the log's last line names what was playing:

```
RUN,engine,fx,voices
CSV,engine,fx,voices,load_pct,max_pct,meter_avg_pct
```

`load_pct` is measured from raw timer ticks. `meter_avg_pct` is libDaisy's
`CpuLoadMeter`, kept alongside because it reported 0.0 for every case in
`bench_space` (cause unexplained); here the two agree within 0.2 points.

then a summary of the largest voice count that stayed under 70% average load.

A step that cannot run in real time reports `CSV,engine,fx,voices,OVER,OVER`
and the sweep moves to the next engine. This matters more than it sounds: an
overrunning audio callback starves every lower-priority interrupt including
SysTick, so `System::GetNow()` and `System::Delay()` stop advancing and the
main thread freezes mid-measurement with the chord still sounding. The first
hardware run died exactly that way, at step 24. The harness therefore clocks
itself from the audio callback (one block = 48 samples = 1 ms exactly) and the
callback drops all voices after 16 consecutive over-budget blocks, which frees
the CPU and lets the sweep continue.

**Read the 70% column, not the 90% one.** Nothing else runs during the sweep —
no 16-pot ADC scan over SPI, no encoder-hub I²C polling, no OLED redraw, no
MIDI. Those need real headroom, so 70% is the honest ceiling and 90% is the
cliff. Audio also plays out of the jacks while it runs, so you can hear each
engine being measured.

### Caveats worth knowing before trusting the numbers

- **Wavetable and Chord aren't in the sweep.** They still need porting from the
  Mutable Instruments source, so the benchmark cannot speak for them. They are
  likely the two most expensive engines in the concept's list.
- **Voices all run the same engine**, which is how the instrument works — engine
  is a per-patch choice.
- **Grain count is capped** at `kMaxGrains` (12), which is also what bounds the
  granular delay's worst-case cost.

## `synth` — the instrument

MIDI in on the TRS jack board and over USB on the USB-C; audio on OUT 1/2, and the same
pair on OUT 3/4. **Polyphony is not fixed**: the voice count is recomputed from
`cost_model.h` whenever the engine or a slot's type changes, so an expensive Space type
costs voices. The serial log on the USB-C prints the count next to the measured and
predicted load every two seconds. If those two drift apart, the cost table is stale and the
benchmarks need re-running (they were measured on Rev A; the Seed is the same, but the 4x4
audio and the chain are new costs).

**The panel is found on the satellite chain, in chain order** (`common/panel_map.h`, the
control map's *Rev B panel* section): the first sixteen pots are the rows, pot bank 1 being
row 1; the first four encoders are the slot column; the fifth is NAV and the sixth MAIN.
Anything missing simply does nothing, so the same build runs on a bare Seed. Pots arrive
conditioned by the SDK (`SatChain::Pot`: smoothed, with a dead zone at each end), so the
Rev A pot conditioning (`common/panel_pot.h`, wiring detection for a harness built
reversed) is no longer used. The OLED is on the motherboard's I²C, which has its own
pull-ups now. `s` on the serial port lists the chain, the map and what every control reads.

The satellites' LEDs: a pot bank blinks slowly while any of its knobs is still waiting for
pickup; the slot encoders light up while SHIFT is held; MAIN blinks fast while the gesture
recorder is armed or recording, and slowly while a loop plays.

The screen shows the preset, the four slot types (bypassed ones struck through), the
parameter you last touched with its value and, when a pot has not caught its stored value
yet, which way to turn to catch it.

Every panel parameter is also on MIDI CC, laid out in panel order:

| CC | What |
|---|---|
| 70–85 | Main layer, panel order: 70 harmonics, 71 timbre, 72 morph, 73 character amt, 74 cutoff, 75 resonance, 76 filter env, 77 movement amt, 78 attack, 79 decay *(also sets release)*, 80 sustain, 81 texture amt, 82 space time, 83 space feedback, 84 space grain, 85 space mix |
| 90–105 | Shift layer, same order: 90 env→timbre, 91 env→morph, 92 LFO rate, 93 character bias, 94 filter type, 95 LFO depth, 96 LFO dest, 97 movement rate, 98 spread, 99 glide, 100 volume, 101 texture tone, 102 grain pitch, 103 grain spread, 104 tilt, 105 space damp |
| 110–120 | 110 engine · 111–114 slot types · 115 voice mode · 116 freeze · 117–120 slot bypass |
| 1, 64 | Mod wheel, sustain pedal |
| Program Change *n* | Load preset slot *n* + 1 |

**CC also goes OUT** of the TRS MIDI jack and over USB-MIDI, on the same map: every panel move is sent as the CC
that would have caused it, so a performance on the knobs can be recorded and played back in.
One message per 10 ms, round-robin across the parameters — MIDI carries about 330 three-byte
messages a second and a 32-parameter panel would saturate it otherwise. A single moving knob
therefore sends ~100 values a second, finer than the pots are scanned.

Memory, Rev B build (2026-12-04): DTCM 48%, SRAM 42% of 480 KB, SDRAM 4%. libDaisy's MIDI handler
(~37 KB, a 256-entry event queue) lives in SDRAM — its DMA buffer is elsewhere,
and MIDI is far too slow for the slower memory to matter.

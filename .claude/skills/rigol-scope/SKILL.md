---
name: rigol-scope
description: Control and read the bench's Rigol DHO802 oscilloscope over USB using pyvisa and pyvisa-py. Use whenever the user mentions the scope, oscilloscope, Rigol or DHO802, or asks to measure a voltage, frequency or signal on the bench, grab a scope screenshot, capture or export a waveform, or change channel, timebase or trigger settings, even if they don't name the instrument.
---

# Rigol DHO802 over USB

`scripts/scope.py` does the work. It must run on the computer the scope is plugged into, not in a cloud container. It has only been run on macOS. It needs `uv` and Homebrew's `libusb`. `uv` builds a small cached environment with pinned pyvisa, pyvisa-py and pyusb on first run, so there is no venv to manage and NI-VISA is not needed.

Run it from this skill's folder, with absolute output paths:

```bash
uv run --script scripts/scope.py info
uv run --script scripts/scope.py measure VPP VAVG FREQ -c 1
uv run --script scripts/scope.py screenshot /path/screen.png
uv run --script scripts/scope.py waveform /path/wave.csv -c 1
uv run --script scripts/scope.py waveform /path/wave.csv -c 1 --raw
uv run --script scripts/scope.py scpi ':CHAN1:SCAL 0.5' ':CHAN1:SCAL?'
```

- `waveform` saves the 1000 on-screen points as `time_s,volts`. `--raw` saves the full capture memory.
- `scpi` sends any commands in order, prints replies to queries, then prints the scope's error queue.

## Working method

1. Run `info` first. Readings only mean something with the right channel on, and the probe ratio set on the scope must match the switch on the probe, or every voltage is off by that factor.
2. Take a screenshot and look at it. It shows clipping, a bad timebase or an unstable trigger faster than numbers do.
3. Measure or capture. For frequency, get at least two full cycles on screen.
4. Report values with the settings they were taken at.

## Side effects

The user may be standing at the scope, so leave it as you found it.

- Reading a measurement adds it to the Result panel on the scope's screen. `:MEAS:CLE` clears the panel, but clears the user's own items too, so check a screenshot first.
- `--raw` stops acquisition during the read, then resumes it if it was running. In a single-shot setup, resuming replaces the captured event and can lose it. If the scope is waiting for a trigger, ask before using `--raw`.
- Note the old value before changing a setting, and say what you changed. Avoid `*RST` and `:AUT` (autoset) unless asked, because they discard the user's setup.

## Reading results

- "no valid reading" is the scope's 9.9E37 value. It is normal for FREQ, VTOP, VBASE or VAMP on a flat or untriggered signal. The script already retries, because a newly added item is invalid until the next acquisition.
- A few mV that drifts between reads on an open input is pickup, not a signal.
- While running, each command sees a different acquisition. To compare a measurement with waveform data, send `:STOP` first and `:RUN` afterwards.

## Troubleshooting

- **No instrument found:** check power and the cable, then `ioreg -p IOUSB | grep DHO`. If it is listed there, check `ls /opt/homebrew/lib/libusb*`.
- **Access denied or busy:** another program, such as a browser tab using WebUSB or Rigol's own software, may hold the interface. Ask the user to close it.
- **Timeout after an interrupted read:** rerun once. If it persists, ask the user to replug the USB cable.

## What has been verified

On 2026-12-15, firmware 00.01.03: identity, measurements, screenshots, and CH1 waveforms in both modes. With acquisition stopped, the waveform matched the scope's own VPP and VAVG. Only an open input and 10k-point memory were tested. Changing settings, CH2, and deeper memory were not, so check those results against a screenshot.

#!/bin/bash
# Flash any Rodeo firmware over the USB-C: build, get the board into the Daisy
# bootloader, flash, check it came back, run the firmware's own test if it has
# one. `make flash` in a firmware's folder runs this; see
# rodeo-sdk/docs/guides/flashing.mdx.
#
#   make flash                        in a firmware's folder (common/rodeo.mk)
#   rodeo-sdk/tools/flash.sh --dir instruments/rodeo-demo/firmware
#
#   --dir DIR      the firmware's folder (default: the current one)
#   --test CMD     run CMD in DIR once it's back (make flash: FLASH_TEST)
#   --no-build     it's built already (make flash builds first)
#   --match TEXT   the MIDI port to look for (default: rodeo, or daisy)
#   NAME=VALUE     make variables, for the build and the flash (AUDIO_BITS=24)
#
# Into the bootloader, whichever answers first, watching for up to a minute:
#   - it's there already: the Daisy bootloader waits for ever once asked;
#   - the host protocol's dfu over MIDI, or 'B' on the serial port: every
#     firmware on the SDK's USB (rodeo::UsbTask, HostUsbTask) answers both;
#   - power: the bootloader listens for about 2 s after power-on, so switching
#     the board off and on (or replugging the USB-C) gets there from anything,
#     a firmware with no USB or one that has hung included.
# Needs dfu-util, the ARM toolchain, and python3 with mido (pip install mido
# python-rtmidi). macOS's bash 3.2 (no `timeout`) and Linux.
set -euo pipefail

DIR="$PWD"
TEST=""
BUILD=1
MATCH=""
MAKE_ARGS=()
while [ $# -gt 0 ]; do
    case "$1" in
        --dir) DIR="$2"; shift ;;
        --test) TEST="$2"; shift ;;
        --no-build) BUILD=0 ;;
        --match) MATCH="$2"; shift ;;
        -h|--help) sed -n '2,25p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *=*) MAKE_ARGS+=("$1") ;;
        *) echo "flash: unknown argument '$1' (--help)"; exit 2 ;;
    esac
    shift
done
DIR="$(cd "$DIR" && pwd)"
[ -f "$DIR/Makefile" ] || { echo "flash: no Makefile in $DIR"; exit 2; }
export RODEO_FLASH_MATCH="$MATCH"

step() { printf '\n== %s\n' "$*"; }
# grep reads all of dfu-util's output: with -q it could stop early, and under
# pipefail dfu-util's broken pipe would read as "not found".
in_bootloader() { dfu-util -l 2>/dev/null | grep 0x90000000 >/dev/null; }
# RODEO_SERIAL picks the port when more than one USB serial device is plugged in.
serial_port() {
    if [ -n "${RODEO_SERIAL:-}" ]; then echo "$RODEO_SERIAL"; return; fi
    ls /dev/cu.usbmodem* /dev/ttyACM* 2>/dev/null | head -1 || true
}

# The board's MIDI port, or nothing: one whose name has RODEO_FLASH_MATCH in it,
# or by default "rodeo" or "daisy".
midi_port() {
    python3 - <<'PY' 2>/dev/null || true
import mido, os, sys
want = os.environ.get('RODEO_FLASH_MATCH', '').lower()
def ours(name):
    name = name.lower()
    return want in name if want else ('rodeo' in name or 'daisy' in name)
names = [n for n in mido.get_output_names() if ours(n)]
print(names[0] if names else '')
sys.stdout.flush(); os._exit(0)
PY
}

send_dfu() {
    python3 - "$1" <<'PY'
import mido, os, sys
with mido.open_output(sys.argv[1]) as o:
    # The host protocol's dfu: F0 7D 52 44 02 09 F7 (mido adds F0 and F7)
    o.send(mido.Message('sysex', data=[0x7D, 0x52, 0x44, 0x02, 0x09]))
sys.stdout.flush(); os._exit(0)
PY
}

send_b() {
    python3 - "$1" <<'PY'
import os, sys
fd = os.open(sys.argv[1], os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
os.write(fd, b'B'); os.close(fd)  # alone: the SDK only takes a 'B' on its own
PY
}

command -v dfu-util >/dev/null || { echo "flash: needs dfu-util (macOS: brew install dfu-util)"; exit 1; }
python3 -c 'import mido' 2>/dev/null || echo "flash: python3 has no mido, so no MIDI (pip install mido python-rtmidi); trying serial and power only"

if [ $BUILD = 1 ]; then
    step "Build"
    make -C "$DIR" ${MAKE_ARGS[@]+"${MAKE_ARGS[@]}"}
fi

step "Into the bootloader"
asked=""      # how we asked: midi, serial, or nothing yet
asked_at=0
said_unseen=0
said_power=0
start=$SECONDS
until in_bootloader; do
    t=$((SECONDS - start))
    if [ $t -ge 60 ]; then
        echo "flash: no bootloader after a minute. Switch the board off and on (or replug the"
        echo "USB-C) and run this again straight away; see docs/guides/flashing.mdx."
        exit 1
    fi
    port="$(midi_port)"
    serial="$(serial_port)"
    if [ -z "$asked" ] && [ -n "$port" ]; then
        send_dfu "$port" && echo "asked over MIDI ($port)"
        asked=midi; asked_at=$t
    elif [ -z "$asked" ] && [ -n "$serial" ]; then
        send_b "$serial" && echo "asked over serial ($serial)"
        asked=serial; asked_at=$t
    elif [ -z "$asked" ] && [ $said_unseen = 0 ] && [ $t -ge 2 ]; then
        echo "Can't see the board on USB: no MIDI port, no serial port, no bootloader."
        echo "Firmware on the SDK's USB reconnects by itself every 5 s, so give it a moment."
        echo "If nothing shows up, switch the board off and on, or replug the USB-C: the"
        echo "bootloader listens for about 2 s after power-on, and this will catch it."
        said_unseen=1
    fi
    if [ -n "$asked" ] && [ $said_power = 0 ] && [ $((t - asked_at)) -ge 10 ]; then
        echo "It didn't reboot. Switch the board off and on (or replug the USB-C): the"
        echo "bootloader listens for about 2 s after power-on, and this will catch it."
        said_power=1
    fi
    sleep 0.3
done
echo "bootloader found"

step "Flash"
# dfu-util reports an error on the get_status after "Submitting leave request":
# that's the board rebooting into the new firmware, not a failure.
set +e
out="$(make -C "$DIR" ${MAKE_ARGS[@]+"${MAKE_ARGS[@]}"} program-dfu 2>&1)"
status=$?
set -e
echo "$out"
if [ $status -ne 0 ] && ! grep -q "Submitting leave request" <<<"$out"; then
    echo "flash: dfu-util failed (above)"; exit 1
fi

step "Back up"
back=""
start=$SECONDS
while [ $((SECONDS - start)) -lt 20 ]; do
    if [ -n "$(midi_port)" ]; then back="MIDI port: $(midi_port)"; break; fi
    if [ -n "$(serial_port)" ]; then back="serial port: $(serial_port)"; break; fi
    sleep 0.5
done
if [ -n "$back" ]; then
    echo "$back"
elif [ -n "$TEST" ]; then
    echo "flash: flashed, but no MIDI or serial port came back in 20 s, so the test can't run."
    echo "If the Seed LED blinks slowly, it hasn't connected: it retries every 5 s, or replug."
    exit 1
else
    echo "flashed; no MIDI or serial port came back in 20 s (fine for a firmware without USB)"
fi

if [ -n "$TEST" ]; then
    step "Test: $TEST"
    (cd "$DIR" && eval "$TEST")
fi
step "Done"

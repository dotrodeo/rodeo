#!/bin/bash
# Build rodeo-demo and flash it onto the Rodeo over USB-C, then check it.
#
#   instruments/rodeo-demo/firmware/tools/flash.sh                  build, flash, test
#   instruments/rodeo-demo/firmware/tools/flash.sh --no-test        skip the protocol test
#   instruments/rodeo-demo/firmware/tools/flash.sh AUDIO_BITS=24    make variables go to the build
#
# Runs from anywhere. Needs dfu-util, the ARM toolchain, and python3 with mido
# (pip install mido python-rtmidi). Written for macOS's bash 3.2, which has no
# `timeout`, and Linux.
#
# Into the bootloader, the first of these that works (as the flash-rodeo skill):
#   1. it's already there (the Daisy bootloader waits for ever once it has started)
#   2. the host protocol's dfu command over MIDI
#   3. 'B' on the firmware's serial port
#   4. ask for a tap on RESET: the bootloader answers for about 2 s after it
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
FW="$(cd "$HERE/.." && pwd)"
TEST=1
MAKE_ARGS=()
for a in "$@"; do
    case "$a" in
        --no-test) TEST=0 ;;
        -h|--help) sed -n '2,16p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) MAKE_ARGS+=("$a") ;;
    esac
done

step() { printf '\n== %s\n' "$*"; }
# grep reads all of dfu-util's output: with -q it could stop early, and under
# pipefail dfu-util's broken pipe would read as "not found".
in_bootloader() { dfu-util -l 2>/dev/null | grep 0x90000000 >/dev/null; }

# A MIDI port whose name says Rodeo (or Daisy), or nothing.
midi_port() {
    python3 - <<'PY' 2>/dev/null || true
import mido, os, sys
names = [n for n in mido.get_output_names() if 'rodeo' in n.lower() or 'daisy' in n.lower()]
print(names[0] if names else '')
sys.stdout.flush(); os._exit(0)
PY
}

# Wait for a condition, up to $1 seconds, polling twice a second.
wait_for() {
    local seconds=$1; shift
    local i
    for i in $(seq 1 $((seconds * 2))); do
        if "$@"; then return 0; fi
        sleep 0.5
    done
    return 1
}
have_midi_port() { [ -n "$(midi_port)" ]; }

command -v dfu-util >/dev/null || { echo "flash: needs dfu-util (brew install dfu-util)"; exit 1; }
python3 -c 'import mido' 2>/dev/null || echo "flash: python3 has no mido, so no MIDI: pip install mido python-rtmidi"

step "Build"
make -C "$FW" ${MAKE_ARGS[@]+"${MAKE_ARGS[@]}"}

step "Into the bootloader"
if in_bootloader; then
    echo "already in the bootloader"
else
    port="$(midi_port)"
    if [ -n "$port" ]; then
        python3 - "$port" <<'PY'
import mido, os, sys
with mido.open_output(sys.argv[1]) as o:
    # The host protocol's dfu command: F0 7D 52 44 02 09 F7 (mido adds F0/F7)
    o.send(mido.Message('sysex', data=[0x7D, 0x52, 0x44, 0x02, 0x09]))
print('sent dfu to', sys.argv[1]); sys.stdout.flush(); os._exit(0)
PY
    else
        serial="$(ls /dev/cu.usbmodem* /dev/ttyACM* 2>/dev/null | head -1 || true)"
        if [ -n "$serial" ]; then
            echo "no Rodeo MIDI port: sending 'B' to $serial"
            python3 - "$serial" <<'PY'
import os, sys
fd = os.open(sys.argv[1], os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
os.write(fd, b'B'); os.close(fd)
PY
        fi
    fi
    if ! wait_for 15 in_bootloader; then
        echo "The Rodeo didn't go into its bootloader. Tap RESET on the board now (waiting 30 s)."
        wait_for 30 in_bootloader || { echo "flash: no bootloader on the USB-C; see the flash-rodeo skill"; exit 1; }
    fi
    echo "bootloader found"
fi

step "Flash"
# dfu-util reports an error on the get_status after "Submitting leave request":
# that's the board rebooting into the new firmware, not a failure.
set +e
out="$(make -C "$FW" ${MAKE_ARGS[@]+"${MAKE_ARGS[@]}"} program-dfu 2>&1)"
status=$?
set -e
echo "$out"
if [ $status -ne 0 ] && ! grep -q "Submitting leave request" <<<"$out"; then
    echo "flash: dfu-util failed"; exit 1
fi

step "Back up"
if ! wait_for 20 have_midi_port; then
    echo "flash: the MIDI port didn't come back in 20 s. If the Seed LED blinks slowly, replug the USB-C."
    exit 1
fi
echo "MIDI port: $(midi_port)"

if [ $TEST = 1 ]; then
    step "Protocol test"
    python3 "$HERE/midi_protocol_test.py"
fi
step "Done"

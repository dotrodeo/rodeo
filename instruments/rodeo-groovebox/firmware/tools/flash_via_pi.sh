#!/bin/sh
# Flash rodeo-groovebox through the Pi that is the Rodeo's USB host: build here,
# copy the binary to the Pi, and there stop the screen (it holds the MIDI port),
# ask the Rodeo for its bootloader over MIDI (the host protocol's dfu), flash
# with dfu-util as `make program-dfu` does, then start the screen again.
#
#   instruments/rodeo-groovebox/firmware/tools/flash_via_pi.sh [user@host]
#
# The host is the argument, else GROOVEBOX_PI from the environment or from
# local.env at the repo root (gitignored; copy local.env.example), else
# rodeo@rodeo-groovebox.local. The key is SSH_KEY, else GROOVEBOX_PI_KEY, else
# ~/.ssh/groovebox_pi. The Pi needs dfu-util and alsa-utils, and sudo without a
# password; the screen runs as groovebox-screen.service.
set -eu
cd "$(dirname "$0")/.."
ROOT=$(git rev-parse --show-toplevel 2>/dev/null || echo ../../..)
# shellcheck source=/dev/null
[ -f "$ROOT/local.env" ] && . "$ROOT/local.env"
PI="${1:-${GROOVEBOX_PI:-rodeo@rodeo-groovebox.local}}"
SSH_KEY="${SSH_KEY:-${GROOVEBOX_PI_KEY:-$HOME/.ssh/groovebox_pi}}"
make
scp -q -i "$SSH_KEY" build/rodeo-groovebox.bin "$PI":rodeo-groovebox.bin
ssh -i "$SSH_KEY" "$PI" '
set -e
sudo systemctl stop groovebox-screen || true
dev=$(amidi -l | awk "/Groovebox|Rodeo/{print \$2; exit}")
[ -n "$dev" ] && amidi -p "$dev" -S "F0 7D 52 44 02 09 F7" || echo "no Rodeo MIDI port: looking for the bootloader anyway"
i=0
until sudo dfu-util -l 2>/dev/null | grep -q 0x90000000; do
    i=$((i + 1)); [ $i -gt 60 ] && { echo "no bootloader: power the Rodeo off and on"; sudo systemctl start groovebox-screen; exit 1; }
    sleep 0.5
done
sudo dfu-util -a 0 -s 0x90040000:leave -D ~/rodeo-groovebox.bin -d ,0483:df11 2>&1 | grep -E "File downloaded|rror" || true
i=0
until amidi -l | grep -q Groovebox; do i=$((i + 1)); [ $i -gt 30 ] && break; sleep 1; done
amidi -l | grep Groovebox || echo "the Rodeo has not come back on USB"
sudo systemctl start groovebox-screen
'

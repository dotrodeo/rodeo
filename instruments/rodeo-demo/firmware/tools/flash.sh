#!/bin/bash
# rodeo-demo's flash: the SDK's `make flash` (rodeo-sdk/tools/flash.sh), which
# builds, gets the board into the bootloader, flashes, checks it came back, and
# runs the protocol test after.
#
#   instruments/rodeo-demo/firmware/tools/flash.sh                  build, flash, test
#   instruments/rodeo-demo/firmware/tools/flash.sh --no-test        without the test
#   instruments/rodeo-demo/firmware/tools/flash.sh AUDIO_BITS=24    make variables
set -euo pipefail
FW="$(cd "$(dirname "$0")/.." && pwd)"
args=()
for a in "$@"; do
    case "$a" in
        --no-test) args+=("FLASH_TEST=") ;;
        -h|--help) sed -n '2,8p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) args+=("$a") ;;
    esac
done
exec make -C "$FW" flash ${args[@]+"${args[@]}"}

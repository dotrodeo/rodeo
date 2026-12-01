#!/bin/sh
# The screen on http://localhost:5174, where Chrome allows Web MIDI with SysEx
# (rodeo's CLAUDE.md, "Gotchas"). Plug the Rodeo into this computer first.
cd "$(dirname "$0")" && exec python3 -m http.server 5174 --bind 127.0.0.1

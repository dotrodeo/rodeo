# CLAUDE.md

Rodeo is a modular synth **platform**: a Daisy Seed host motherboard plus a family of
satellite and rear-I/O boards. The boards are the product; `instruments/` holds
reference builds that show what the platform can do. `README.md` has the full layout
and where each source-of-truth doc lives. Read it before touching hardware or firmware.

**This repo is public** (`github.com/dotrodeo/rodeo`), and the website deploys from it.

## Working rules

- **Commit on `main`**, with an explicit pathspec. No feature branches unless asked.
- **Push only when the maintainer says so** ("push it", or "commit and push"). Before pushing,
  `git fetch` and check `main..origin/main` for commits that landed meanwhile.
- **Never sweep in work that isn't yours.** The checkout often has the maintainer's uncommitted
  KiCad edits and untracked folders: leave them alone, and never `git add -A` or `.`.
- **A change made in a worktree isn't done until it's on `main`.** Check with
  `git log --oneline -- <path>`.
- **Before trusting a doc, check which branch is checked out.** The main checkout can
  sit on a feature branch ahead of `main`, and a stale copy reads like a current one.
- **Ask before deleting or installing anything** that wasn't asked for.
- **Commit messages** end with the `Co-Authored-By` line for the model.

## Public claims

- **A board is "ordered" or "at the fab" only when the maintainer says the order is placed.**
  After an upload it is "uploaded to JLC, not yet ordered". The site states hardware
  status publicly, and an inferred "at the fab" once had to be reverted.
- Website specs render only from `web/src/data/boards.ts`, never in prose
  (`planning/WEB_CLAIMS_AUDIT.md`). `npm --prefix web run check` enforces it.
- **Don't name competitors' products** in docs, comments or copy; describe the idea instead.
- Copyright notices say `DOT RODEO LLC`.

## Layout in one breath

- `hardware/`: the Rev B boards, one self-contained KiCad project each, with its own
  `lib/`.
- `rev-a/`: the frozen Rev A boards and SDK (`rodeo-sdk/v0.2.0`), which rodeo-001 and
  rodeo-002 still build against.
- `rodeo-sdk/`: the Rev B SDK.
- `rodeo-satellite/`: the satellites' CH32V003 firmware.
- `instruments/rodeo-demo/`: the Rev B demo synth, plus its web editor.
- `instruments/rodeo-phone/`: a phone as Rodeo's effects unit, over USB audio.
- `instruments/rodeo-groovebox/`: a four-track groovebox; a Raspberry Pi draws its screen.
- `tools/`: `tools/kicad/` (review and fab scripts), `tools/rodeo-console/` and
  `tools/product-photo/`.
- `web/`: the site.
- `planning/`: the design docs.

**Satellites follow the satellite pattern, not the daughterboards':** 20 mm strips,
SMD on the bottom only. The maintainer lays out the button bank himself.

## Skills

`.claude/skills/` covers the recurring jobs. Use them rather than improvising:

| Skill | For |
|---|---|
| `flash-rodeo` | Flashing a Rev B firmware over USB-C, and recovering USB |
| `test-console-on-rodeo` | Checking the console or editor in Chrome against the board |
| `jlc-production-files` | Gerbers, BOM, CPL, panels, STEP for renders |
| `review-kicad-board` | Schematic, board and BOM review |
| `align-3d-models` | Parts without a 3D model |
| `product-photos` | Module photos: cutout, straighten, matched colour, social/shop crops |

**KiCad and JLC work goes through `tools/kicad/`.** If a script lacks something,
extend it in the repo; don't write a one-off in a scratchpad.

## Commands

```bash
make -C rodeo-sdk/common/tests test          # SDK host tests (CI runs these)
make -C rodeo-sdk/common/tests usb-desc      # every firmware's USB descriptors vs golden files
make -C instruments/rodeo-demo/firmware/tests test   # rodeo-demo's synth on the host: headroom, NaN, levels
make -C instruments/rodeo-phone/firmware/tests test  # rodeo-phone's arp, and its riff through the synth
make -C instruments/rodeo-groovebox/firmware/tests test  # rodeo-groovebox's sequencer, and its tracks through the synth
make -C rodeo-satellite/tests test           # satellite host tests
make -C instruments/rodeo-demo/firmware      # build; flash with the flash-rodeo skill
make -C instruments/rodeo-demo/firmware flash    # any firmware: build, bootloader, flash, its test
python3 instruments/rodeo-demo/firmware/tools/midi_protocol_test.py   # against a plugged-in Rodeo

cd tools/rodeo-console && npx tsc --noEmit -p . && node --test test.ts
cd instruments/rodeo-demo/editor && npx tsc --noEmit -p . && node --test test.ts src/*.test.ts
cd rodeo-sdk/host-js && node --test src/*.test.ts   # the host protocol client
cd instruments/rodeo-groovebox/app && npm test && npx tsc --noEmit   # the groovebox phone app

npm --prefix web run check                   # types, claims, assets
```

## Gotchas

- **Web MIDI with SysEx is allowed on `localhost:5173` and `:5174` only.** Run the
  console on 5173 and the editor on 5174; any other port hangs on the permission prompt.
- **Per-machine values live in `local.env`** at the repo root (gitignored; copy
  `local.env.example`): the groovebox Pi's address and key, a serial port. Never commit
  a home path, hostname, LAN address or account id; the repo is public.
- **macOS has no `timeout`.**
- **mido scripts must end with `sys.stdout.flush(); os._exit(0)`**, or they hang on exit.
- **OpenSCAD** (`hardware/mounting/`) needs the sandbox off, and takes about a minute
  per rail segment.
- **`lcsc_fill.py` and `rear_panels.py` write KiCad files.** Close the schematic in
  KiCad first, or its next save overwrites the change.
- **The rodeo-demo editor imports `rodeo-console` and `@dotrodeo/rodeo-host` by `file:`
  path,** so a console change shows up in the editor with no publish step.

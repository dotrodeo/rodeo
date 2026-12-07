# product-photo

Batch pipeline for consistent product shots of Rodeo modules: background removal,
straightening and perspective correction, matched white balance and exposure, and
exports framed the same way in several aspect ratios.

```bash
python3 -m venv ~/.venvs/product-photo
~/.venvs/product-photo/bin/pip install -r tools/product-photo/requirements.txt
~/.venvs/product-photo/bin/python tools/product-photo/product_photo.py process shoot/ -o shoot-out --geometry flat
```

The first run downloads the cutout model (about 180 MB for the default
`isnet-general-use`) into `~/.u2net/`.

## What a run writes

| Path | What |
|---|---|
| `master/<name>.png` | full-resolution transparent cutout, colour-corrected and straightened |
| `square/`, `portrait/`, `landscape/` | framed exports (`--formats` changes the list) |
| `qc/<name>.jpg` | the original with the backdrop tinted magenta, mask outline green, detected board edge orange, gray card cyan |
| `contact-sheet.jpg` | first format side by side, `[!]` marks shots with warnings |
| `report.json` | per shot: neutral measured, RGB gains, rotation, board corners, warnings |

## How consistency works

Every shot is measured against a neutral: the backdrop around the subject by
default, or a gray card with `--card x,y,w,h`. Each channel is scaled so that
neutral lands on one level shared by the whole set (the set's median, a `--ref`
shot's, or `--level`). One gain per channel fixes white balance and exposure at
once, in linear light, so the subject's colours line up across the set.

This assumes a neutral backdrop (white, gray or black seamless) and the same
lights for the set. With a coloured backdrop, use a gray card.

## Geometry

- `--geometry level` (default): rotate so the subject sits square to the frame.
  Right for angled hero shots.
- `--geometry flat`: also remove perspective, for top-down shots of a flat board.
  Each board edge is the dominant straight line of the outline, so rounded corners
  and parts overhanging an edge (jacks, knobs) don't move it. Add `--aspect 20:100`
  (the board's real width:height) to fix the proportions exactly.
- `--geometry none`: leave it.

## Holes

`--holes auto` (default) cuts out mounting holes, even where the cutout model missed
them, and fills every other gap the model leaves in a board. It finds round
openings with a circle transform and keeps the ones with a smooth, backdrop-coloured
middle (allowing for the shade the board casts into the hole) and a crisp edge
against board, silkscreen or a plated ring; a second pass catches openings that
match a bright backdrop exactly. Encoder shafts, knob tops, square pads and
lettering are rejected. `fill` closes every gap; `keep` trusts the model.

## Shots taken the other way round

`--rotate IMG_0431=90,IMG_0428=180` turns those shots clockwise before anything
else, so a set reads the same way up.

## Turntable video

`video` cleans up a clip of one board turning on a turntable:

```bash
~/.venvs/product-photo/bin/python tools/product-photo/product_photo.py video clip.mp4 -o clip-out \
  --board 90x112 --radius 4 --ref shoot-out/master/IMG_4796.png
```

- Every frame is cut out (u2net, about 3 frames a second on 4 cores; `--work DIR` keeps
  the frames and masks so a re-run skips this).
- The board itself is drawn from its known shape, not from the cutout: `--board WxH`
  and `--radius` come from its KiCad Edge.Cuts, `--thickness` adds its edge, and the
  mounting holes come from `--hole-inset`/`--hole-d` (four corner holes) or
  `--holes 'x,y;...'`. Its corners are tracked through the clip and smoothed over time
  (`--edge-smooth`), so the outline is steady instead of following the model's
  per-frame noise, and shiny parts (SD socket) can't be lost. The model's mask only
  adds parts that stick out past the board. Backdrop the model kept is trimmed first
  (`--no-trim-halo` turns that off for boards with white parts overhanging an edge).
- The camera's roll is measured from the board's corners: each traces an ellipse
  around the turntable whose long axis is level when the camera is. It needs most of a
  turn; otherwise pass `--roll`.
- The board is centred in every frame, which removes hand shake and the wobble of a
  board placed off-centre, at one scale for the whole clip (`--fill`).
- `--ref` matches a still's colour: one per-channel gain and offset in linear light
  that maps the clip's silkscreen white and solder mask onto the still's.
- The turn is closed into a loop: trimmed where the board comes back to its first
  frame, or, when the clip stops just short, with a few blended frames.

It writes `<name>-square/portrait/story.mp4` (H.264, padded with the background),
`<name>-before-after.mp4` and
`<name>-report.json` (turn, roll, colour, holes found per frame, warnings). Needs
`ffmpeg` on the PATH.

`--transparent` also writes `<name>-transparent.webm` and `.mov` (ProRes 4444), but
they're off by default: without the backdrop to hide it, the per-frame cutout still
wobbles at the board's edge, and the maintainer judged it not usable.

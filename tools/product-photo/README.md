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

`--holes auto` (default) cuts out round openings that show the backdrop right
through their middle, such as mounting holes, even where the cutout model missed
them, and fills every other gap the model leaves in a board. White silkscreen on a
white backdrop isn't mistaken for a hole because it isn't round, or (a bold "O")
isn't backdrop-coloured in the middle. `fill` closes every gap; `keep` trusts the model.

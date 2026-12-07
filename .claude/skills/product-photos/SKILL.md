---
name: product-photos
description: Edit a set of Rodeo product photos so they match: cut out the background, straighten and fix perspective, match white balance and exposure, export social and e-commerce crops.
---

# Product photos

Turn a shoot of Rodeo modules into a consistent set: same white balance, same
exposure, same framing, clean cutouts. The work is done by
`tools/product-photo/product_photo.py` (README beside it).

Process the whole set in one run. Consistency comes from measuring every shot
against one shared neutral, so running shots one at a time defeats it.

## 1. Setup (once per machine)

```bash
python3 -m venv ~/.venvs/product-photo
~/.venvs/product-photo/bin/pip install -r tools/product-photo/requirements.txt
```

The first run downloads the cutout model (~180 MB) to `~/.u2net/`, so run it on a
machine with disk to spare. Ask the maintainer before installing if the venv isn't there.

## 2. Check the shoot before processing

Look at a few originals first. Tell the maintainer about any of these, because no edit fully
fixes them:

- Backdrop blown out to pure white (common on a white sweep). The cutout is fine,
  but white balance and exposure can't be measured from it, so the set won't be
  colour-matched. Shoot the backdrop about a stop under white, or put a gray card
  in frame and use `--card`.
- Backdrop isn't neutral (coloured paper). Gray card needed, same spot each shot.
- Lights, camera white balance or exposure changed partway through the set. The
  pipeline corrects it, but large corrections (warned in the report) cost quality.
- Subject touches the frame edge, or highlights on knobs and jacks are blown out.
- Phone shots: fine, ICC (Display P3) is converted to sRGB; HEIC needs pillow-heif.
- White silkscreen running to the board edge on a light backdrop: the cutout can
  spill a thin strip of backdrop along that edge. Check those edges; a darker
  backdrop avoids it.

Shooting advice when the maintainer asks: tripod, top-down for flat boards plus a separate
angled hero shot, fixed manual white balance and exposure, same lights for the whole
set, a gray card in the first frame (or every frame on a coloured backdrop), shoot
JPEG or export RAW to 8/16-bit TIFF.

## 3. Run

```bash
PY=~/.venvs/product-photo/bin/python
T=tools/product-photo/product_photo.py

# top-down shots of flat boards, white background
$PY $T process shoot/top/ -o shoot/out-top --geometry flat

# angled hero shots: only straighten, don't undo perspective
$PY $T process shoot/hero/ -o shoot/out-hero --geometry level --shadow 0.2
```

Pick options from what the maintainer asked for:

| Need | Option |
|---|---|
| Match a shot he likes | `--ref <file>` (its neutral level becomes the target) |
| Gray card in frame | `--card x,y,w,h` (pixels, or 0..1 fractions), same box every shot |
| Known board size | `--aspect W:H` with `--geometry flat`, from the board's real outline |
| Show relative module sizes | `--scale uniform` (only if camera distance was fixed) |
| Transparent PNGs | `--bg transparent` (the `master/` PNGs are always transparent) |
| Brand colour background | `--bg '#rrggbb'` |
| Brighter or darker set | `--level 240` (Derek's preference: the backdrop lands near white) or `--exposure 0.3` (stops) |
| Other sizes | `--formats square=2048x2048,portrait=1080x1350,story=1080x1920` |
| Cleaner edges (slower) | `--model birefnet-general` |
| A shot taken sideways or upside down | `--rotate IMG_0431=90,IMG_0428=180` (clockwise) |
| Holes | default `auto` cuts out round backdrop-coloured openings (mounting holes) and fills the model's other gaps; `fill` closes all; `keep` trusts the model |

Default formats: square 2048x2048 (shop listings), portrait 1080x1350 (Instagram feed),
landscape 1920x1080 (site, video). Subject fills 80% of the frame (`--fill`).

Derek finds the set-median level too dark: start with `--level 240` unless he asks
otherwise, and check `report.json` for clipped silkscreen.

Keep top-down and hero shots in separate runs: they need different geometry, and
each set should match within itself.

## 4. Review before handing over

Always look at these yourself before reporting done:

1. The run's printed warnings and `report.json` (large gains, clipped neutral or
   highlights, subject at the frame edge, flat fell back to level, `holes` count:
   a typical board has 4 mounting holes).
2. `contact-sheet.jpg`: do the boards' blacks, silkscreen whites and copper match
   across shots? Are they all the same size in frame and square to it?
3. `qc/<name>.jpg` for any shot that looks off: magenta is what was treated as
   background, green is the mask outline, orange the detected board edge. A knob
   tinted magenta means the cutout ate it; an orange quad that misses a board corner
   means the perspective is wrong.
4. Composite one `master/` PNG over magenta and check that mounting holes are cut
   out, nothing else is, and there are no dark blotches in the solder mask.
5. Zoom into one export at 100% at a board corner and around a knob to check edges.

Fixes: wrong cutout, try `--model birefnet-general`; wrong quad, try `--aspect` or
fall back to `--geometry level`; one shot far off in colour, check it was lit the
same, or use a gray card.

## 5. Deliver

Put outputs next to the originals (`<shoot>/out-*`), not in the repo: photos are
large and the repo is public. Send the maintainer the contact sheet and say where the folders
are. Only copy specific images into `web/` when he asks for them on the site, and
keep board specs out of image captions (site specs come from `web/src/data/boards.ts`).

If the script is missing a feature, extend `tools/product-photo/product_photo.py`
rather than writing a one-off.

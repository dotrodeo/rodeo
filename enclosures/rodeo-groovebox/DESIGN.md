# rodeo-groovebox enclosure: design brief

The brief for the CAD model of the [`rodeo-groovebox`](../../instruments/rodeo-groovebox/)
enclosure. The maintainer chose this layout on 2026-12-08 from concept renders. It is
the input to the Fusion model, not the record of it: once the model exists, its README
describes the parts as built.

![Plan and side view](design-drawing.png)

## What it holds

| Part | Size | Where |
|---|---|---|
| 2 × `rodeo-pot-bank-4` | 20 × 100 mm strips, 4 pots on 25 mm centres | Left of the screen, two columns |
| 3 × `rodeo-encoder-bank-4` | the same | Right of the screen, three columns |
| 7" HDMI display, MPI7002 (1024 × 600) | glass 164.28 × 99.17; PCB 164.9 × 124.27; stack 8.88 mm (PCB 1.6, LCD 3.5, CTP 1.48, tapes); HDMI 6.27 mm below the PCB | Centred in the deck |
| `rodeo-motherboard` | 90 × 112 mm, holes 82 × 104 | Floor, under the screen, on `rodeo_motherboard_frame` |
| Rear I/O: `rodeo-audio-3.5mm`, `rodeo-midi`, `rodeo-power-switch`, `rodeo-power-usbc` | their FR4 panels: 70, 50, 40 and 50 mm wide, 40 tall | Back wall, on the rear rail and top rail ([`hardware/mounting/`](../../hardware/mounting/)) |
| Raspberry Pi Zero | 65 × 30 mm | Floor, under the pot banks |

The display's maker drawing is `MPI7002_Size.pdf` on lcdwiki. It gives four Ø3.0 mounting
holes 156.90 × 114.96 mm apart, but not where they sit on the PCB. Measure the screen
itself before drawing its mount.

## Shape

- **Body:** 325 × 165 mm between two 18 mm wood cheeks (361 mm overall). It is
  **75 mm tall at the back and 40 at the front**, so the deck slopes about 12°
  (atan(35/165)).
- **Cheeks:** hardwood, 18 mm thick. They follow the body's profile, stand 4 mm proud of
  the deck and overhang the front and back by about 1.5 mm. Corners have a 3 mm
  radius. A printed cheek is fine for the first build.
- **Walls and deck:** 3 mm thick.

## Coordinates

These are the coordinates the drawing and renders use. x runs across, from the
player's left to right, and the body's centre is at x = 0. y is up, with y = 0 under the
floor and the floor's top (the mounting datum) at y = 3. z points toward the player,
with the body running from z = −82.5 (back) to +82.5 (front). The deck surface is
y = 57.5 − z·tan 12° at its centre line.

**On the deck** (measured along the slope from the deck's centre, x unchanged):

| What | x | Along the slope |
|---|---|---|
| Pot columns | −142.5, −117.5 | rows at −33.2, −8.2, +16.8, +41.8 |
| Encoder columns | 92.4, 117.4, 142.4 | the same rows |
| Screen window, 160 × 92, r 1.5 | centred on −12.55 | centred on +4.3 |
| Screen glass, 164.3 × 99.2, behind the window | the same | the same |
| Screen PCB (its connector strip toward the back) | the same | from −70.25 to +53.95 |

- **Panel holes:** Ø9.5 for the pots (M9 bushings), Ø7.5 for the encoders (M7).
  Each bank's status LED shines through a Ø2 hole in the bank PCB, so add a small panel
  hole or light pipe above it. The banks hang from the deck on their bushings, as on the
  demo lid.
- **Screen:** the glass sits under the 3 mm deck, behind the window, and is held from
  below by a printed frame on the deck's underside.

**Inside:**

- **Motherboard:** on its printed frame, x from −68.5 to 43.5 and z from −39.5 to 50.5,
  board top at 15.6 above the datum. Turn it so the **Seed's edge faces the back**, where
  there is most height (the Seed is KiCad `A1`, along one long edge). The 2 × 10 IDC
  header (`J4`) then sits under the front half of the screen.
- **Rear row:** the panels run from x = −152 to +58: audio, then MIDI, switch and USB-C.
  The rail runs from −157 to +63, and the panels' inner face is the wall's inner face
  (z = −79.5). The back wall needs an opening and pocket for the row, 40 tall from the
  datum. Follow the mounting README's heights (boss tops at 6, boards at 14 to 15.6, top
  rail at 31 to 39).
- **Pi Zero:** about x = −130, z −30 to 35, on a small printed plate.
- **HDMI:** the screen PCB's back edge ends about 8 mm from the back wall, so a straight
  HDMI plug won't fit. Plan on a flat FPC HDMI cable or a right-angle adapter, and keep
  its path over the top rail clear.

## Clearances at this height (as modelled)

| | mm |
|---|---|
| Screen PCB over the Seed | 17 |
| Screen PCB over the IDC header with its plug | 9 |
| Screen PCB over the motherboard's front edge (3 mm parts) | 11 |
| The HDMI plug's path over the top rail | 8 |
| Pot banks over the Pi | 18 |
| Control banks over the floor at the front | 26 |

## Printing

The printer is 256 × 256 × 256 mm, so the body prints in parts:

- **Two shells, split at x = 75.** The split falls in the 12 mm gap between the screen
  and the encoder columns, and a shallow shadow line there makes the seam look
  intended. The left shell is 237.5 mm long and the right one 87.5 mm. Each is a
  section of the body (deck, front wall and back wall) that prints **standing on its
  split face**, with no supports, so the deck's face comes out clean. The ends stay
  open, and the cheeks cover them.
- **The rear-panel opening and the screen window** lie entirely in the left shell. In
  print orientation, give their upper edges 45° ceilings, as the demo enclosures do.
- **Floor:** a separate plate, so the boards can be fitted from below. It can be printed
  in two halves, or made as one FR4 or aluminium plate.
- **Joints:** screw the shells together through internal flanges, with M3 heat-set
  inserts and alignment pins. Screw the cheeks on from inside. Use the rails and frames
  from `hardware/mounting/` as they are.
- **Material:** PETG or PLA, as with the demo enclosures.

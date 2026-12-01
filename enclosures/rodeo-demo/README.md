# rodeo-demo enclosure

A two-part printed enclosure for [`rodeo-demo`](../../instruments/rodeo-demo/): a body that
holds the motherboard and rear I/O boards, and a lid that carries the control satellites.
181 × 128 × 57 mm closed.

The rear boards sit on the **side walls**, each behind its own FR4 panel
([`hardware/panels/`](../../hardware/panels/)). The front stays clear. The lid takes five
banks of four controls on the 25 mm grid (2 × `rodeo-pot-bank-4`, 3 × `rodeo-encoder-bank-4`),
left-justified, leaving the +X end empty for now.

| File | What | Frame |
|---|---|---|
| `rodeo-demo-enclosure-body.step` | Body, for CAD | Assembly (Y up) |
| `rodeo-demo-enclosure-lid.step` | Lid, for CAD | Assembly (Y up) |
| `rodeo-demo-enclosure-body.stl` / `.3mf` | Body, for printing | **Print orientation**, floor down |
| `rodeo-demo-enclosure-lid.stl` / `.3mf` | Lid, for printing | **Print orientation**, top face down |

The STLs and 3MFs load in the slicer ready to print: Z up, sitting on the bed, no rotation needed.

**Source:** the Fusion design `Demo Enclosure S1` (project Rodeo), v9. Edit there, then
re-export. The original `Demo Enclosure` design is kept as it was and is not this part.

## Printing

Both parts print **without supports** on a 256 × 256 bed.

| | Body | Lid |
|---|---|---|
| Orientation | Floor down | Top face down |
| Size on the bed | 181 × 128 × 49.8 mm | 181 × 128 × 11.2 mm |
| Overhangs | One: the 2.07 mm ledge at the top of each panel pocket. Everything else is ≤ 45° | None |

- **Material:** PLA. It's accurate and bridges well, but it creeps under sustained load and
  softens around 60 °C. The four lid-screw inserts are the only ones loaded in inter-layer
  tension, so keep it out of a hot car. Use PETG or ASA if it will live near heat or sun.
- **Settings:** 0.4 mm nozzle, 0.2 mm layers, 3 walls (the lid skirt is exactly 3 × 0.4 mm),
  15–20 % infill, no brim needed.
- Every outer edge on the bed has a 0.5 mm chamfer, so elephant's foot doesn't stop the lid
  from seating.
- The side-wall windows have 45° ceilings instead of a flat bridge, so they need no supports.

## Hardware

| Qty | Part | Where | Hole |
|---|---|---|---|
| 16 | M3 heat-set insert | Side walls: the rear panels' screws | Ø4.0 × 5 mm, horizontal |
| 12 | M3 heat-set insert | Floor bosses: the boards | Ø4.0 × 5 mm |
| 4 | M3 heat-set insert | Body corners: the lid screws | Ø4.0 × 8 mm |
| 4 | M3 × 12 screw | Lid to body | Ø3.4 through the 7.2 mm lid |

Check each hole against your insert's datasheet before printing: a 5 mm deep hole needs an
insert that is at most 4 mm long. The lid screws sit proud of the top face, so use button heads.

## Fit

All clearances are as modeled and checked in Fusion, with zero interference between the
lid and body and against every board.

| Joint | Clearance |
|---|---|
| Lid skirt over the body's rebate (tongue: 2.6 mm front/rear, 7.6 mm sides) | 0.20 mm |
| Lid spigot inside the body's walls | 0.20 mm |
| FR4 panel in its side-wall pocket | 0.25 mm per side, 0.3 mm at the top |

The lid locks to the body in both directions: the skirt stops the walls bulging out, and the
spigot stops them caving in.

**Fit tests on the first print:** the lid seats and lifts off without forcing; each FR4
panel drops into its pocket; inserts go in square; and every control's bushing passes
through the lid with room for its washer and nut.

# MPRLS breath mouthpiece

A printed mouthpiece for a breath controller. It snaps onto the
[Adafruit MPRLS ported pressure sensor breakout](https://www.adafruit.com/product/3965)
(product 3965), seals over the sensor's steel port, and gives the player a vented
mouthpiece to blow into. One part, no screws, no supports.

![Snapped onto the breakout](renders/assembled.png)

| File | What | Frame |
|---|---|---|
| `mprls_mouthpiece.py` | **Source** (CadQuery). Every dimension is a named constant at the top. | |
| `mprls-mouthpiece.step` | The part, for CAD | Board frame: the PCB's top face is Z = 0, origin at the outline's lower-left corner |
| `mprls-mouthpiece.stl` / `.3mf` | The part, for printing | **Print orientation**: flat top on the bed |
| `render.py` | Preview renders, called by `--render` | |
| `renders/` | Previews | |

## How it works

- **Port seal.** A 2.55 mm bore slides 2.8 mm down the sensor's 2.5 mm steel port. Printed
  holes come out a little small, so it prints as a press fit. The bore has a lead-in
  chamfer and stops 0.4 mm above the port's tip, so the port never bottoms out and the snap
  clips always close.
- **Air path.** The mouthpiece's channel runs back over the board to a dead-end duct above
  the sensor. A 1.6 mm tap drops from the duct into the port bore. The sensor sees the
  static pressure in the mouthpiece; no air flows through it.
- **Bleed vents.** Two 1.5 mm holes through the mouthpiece's underside, 7 mm past the
  board's edge, let the player blow a steady stream instead of pressurising a closed
  volume. They also drain condensation away from the board.
- **Snap clips.** Two cantilever arms run down the board's long edges, between the header
  row and the mounting holes. Their hooks reach 0.7 mm under the board. Two standoffs press
  down on the plated rings around the mounting holes, with pegs that sit loosely in the
  holes. The port bore does the locating.
- **Pin headers.** The cap stops 1.4 mm short of the header pads, so the whole 7-pin row is
  open on both faces. Pins up, pins down and jumper housings all fit.

![Section through the port and one bleed vent](renders/section.png)

![Underside](renders/adapter-underside.png)

## Where the numbers come from

- **Board:** Adafruit's EagleCAD file,
  [`Adafruit MPR pressure sensor.brd`](https://github.com/adafruit/Adafruit-MPRLS-Pressure-Sensor-Breakout-PCB).
  - The outline is 17.78 × 16.51 mm.
  - The 2.5 mm mounting holes are at (2.54, 13.97) and (15.24, 13.97).
  - The 1×7 header runs along Y = 2.54.
  - The sensor's port is at (8.95, 8.91).
  - Nothing but silkscreen is on the underside.
- **Sensor:** Honeywell's MPR series datasheet, long port with silicone gel (MPRLS).
  - The port is 2.5 mm in diameter.
  - The port's tip is 5.8 mm above the board.
  - The ceramic body is 5 × 5 mm and about 2.2 mm tall. The cap clears it by 0.8 mm.
- **PCB:** assumed 1.6 mm thick (`PCB_T`).

`python3 mprls_mouthpiece.py --check` builds a simple model of the board, with the PCB,
sensor, port, the tallest parts and the header, and confirms the adapter doesn't intersect
it. It prints the clearances:

```
adapter ∩ board volume: 0.0000 mm³ (want 0)
cap over sensor body: 0.80 mm
cap over tallest SMD: 1.70 mm
port engagement: 2.80 mm, port tip to bore end: 0.40 mm
cap edge to header pad edge: 1.37 mm
snap arm: free length 12.1 mm, peak strain 0.9 % (PETG is fine below ~4 %)
adapter size: 20.6 x 43.7 x 14.7 mm
```

## Printing

- **Material:** PETG. The clips work in PLA too, but PETG takes repeated snapping better. Use
  a food-safe filament if anyone will play it for long.
- **Orientation:** the STL and 3MF are already oriented, flat top on the bed. Print without
  supports.
- **Settings:** 0.4 mm nozzle, 0.2 mm layers (0.12 mm gives a better port bore), 3 walls.
  Use 100 % infill or enough walls that the arms come out solid.
- **Overhangs:** the duct and the mouthpiece channel are short bridges. The catch face of
  each hook is a 0.7 mm flat overhang.

## Fitting and tuning

1. **Check the port fit first.** Push the bore onto the port by hand. If it won't go, run a
   2.5 mm drill through the bore by hand. If it's loose, a ring of silicone sealant or a
   short sleeve of thin silicone tube over the port seals it. To change the print instead,
   set `PORT_BORE_D`.
2. **Press it on.** Press it straight down onto the board, port first, until both hooks
   click under the board's edges. To remove it, spread the arms outward.
3. **Tune the resistance with the vents.** Two 1.5 mm vents give about the open area of one
   2.1 mm hole. That's roughly 3 kPa of back pressure at a comfortable 0.15 L/s of breath,
   which is well inside the sensor's range.
   - For a freer blow, drill the vents out.
   - For more resistance, tape over one vent.
   - To print a different size, set `VENT_D`.

## Rebuilding

```bash
pip install cadquery trimesh matplotlib
python3 mprls_mouthpiece.py            # STEP, STL, 3MF
python3 mprls_mouthpiece.py --check    # plus the clearance check against the board model
python3 mprls_mouthpiece.py --render   # plus renders/*.png
```

## Not yet tried

This hasn't been printed yet. Check these on the first print:

- The port press fit.
- How well the hooks catch on the actual board's thickness.
- The datasheet's 2.2 mm body height. If the cap sits proud of the standoffs, raise
  `CAP_Z0`.

# rodeo-demo printed enclosure

A fully printed enclosure for [`rodeo-demo`](../../instruments/rodeo-demo/). It needs no
screws, heat-set inserts or FR4 panels. It holds the same hardware as the
[insert-and-screw enclosure](../rodeo-demo/): the motherboard, the four rear I/O boards
and five control banks (2 × `rodeo-pot-bank-4`, 3 × `rodeo-encoder-bank-4`), in the same
181 × 128 × 57 mm outline. Panel-mount controls still use their own nuts and washers.

It prints as three parts:

- **Body:** the I/O cutouts are printed into the side walls.
- **Lid:** this is the other enclosure's lid with its screw holes filled. It snaps on.
- **Pins:** a plate of 16 push-pins that hold the boards down (12 are used, 4 are spares).

| File | What | Frame |
|---|---|---|
| `rodeo-demo-printed-body.step` | Body, for CAD | Assembly (Y up) |
| `rodeo-demo-printed-lid.step` | Lid, for CAD | Assembly (Y up) |
| `rodeo-demo-printed-pin.step` | One push-pin, for CAD | Pin axis along X, head at the origin |
| `rodeo-demo-printed-body.stl` / `.3mf` | Body, for printing | **Print orientation**, floor down |
| `rodeo-demo-printed-lid.stl` / `.3mf` | Lid, for printing | **Print orientation**, top face down |
| `rodeo-demo-printed-pins-x16.stl` / `.3mf` | 16 pins, for printing | **Print orientation**, lying on a flat |

The STLs and 3MFs load in the slicer ready to print: Z up, sitting on the bed, no rotation
needed.

**Source:** the Fusion design `Demo Enclosure P1` (project Rodeo). Edit there, then
re-export. It started as a copy of `Demo Enclosure S1`, which stays as it was.

## Printing

Everything prints **without supports** in **PETG**. The snap fits rely on PETG's
toughness. PLA will work for a fit check, but its pins and lid detents will crack or creep.

| | Body | Lid | Pins |
|---|---|---|---|
| Orientation | Floor down | Top face down | Lying on a flat, prongs side by side |
| Size on the bed | 181 × 128 × 49.8 mm | 181 × 128 × 11.2 mm | 44 × 37 × 2.6 mm |

- **Settings:** 0.4 mm nozzle, 0.2 mm layers, 3 walls, 15–20 % infill. Print the pins at
  100 % infill, or with enough walls that they come out solid.
- Every outer edge on the bed has a 0.5 mm chamfer against elephant's foot.
- **Overhangs:**
  - The jack and USB-C cutouts are short flat bridges.
  - The wall above the I/O and the lid-detent grooves rise at 45°.
  - The only other overhang is the 0.65 mm lip inside each pin boss.
- The pins lie on their side so that the prongs bend along the layers, not across them.
  Don't stand them up.

## Assembly

1. Set each board on its bosses, with the rear boards' jacks through the side walls.
2. Push a pin through each mounting hole until it clicks. The barbs snap open under a lip
   inside the boss. There are 4 pins in the motherboard and 2 in each rear board.
3. Mount the control banks on the lid with their nuts and washers, as before. Then connect
   the satellite cables.
4. Press the lid straight down until all four detents click.

**To take it apart:**

- **Lid:** pull it straight up, using the finger scoops at each end. The detents are 45° both
  ways, so it comes off by hand.
- **Pins:** each boss has a Ø2.6 mm hole through the floor. Push the pin out from below with
  a 2 mm rod or hex key.

## How it holds

| Joint | How | Key numbers |
|---|---|---|
| Board to boss | Split push-pin, barbs snap under a lip | Shank Ø3.1 in a Ø3.2 hole; barbs Ø4.3 through a Ø3.3 lip into a Ø4.6 chamber; 1.3 mm slot |
| Lid to body | Four 45°/45° detent bumps on the lid's inner rim, into grooves in the front and back walls | 0.8 mm bump, 0.8 mm groove, 0.6 mm interference while passing, no preload when seated (0.2 mm all round) |
| Lid location | Skirt over the body's rim, spigot inside the walls, as on the other enclosure. Six anti-rattle ribs on the spigot (two on each end wall, one mid-way along the front and back) take up the play | 0.20 mm clearance each; ribs 2 mm wide, 0.3 mm proud with a 45° lead-in, so 0.1 mm interference against the inner wall |
| Rear I/O | Cutouts in a 1.85 mm side wall, about the same as the FR4 panel it replaces | 0.15 mm per side; the wall stands 0.15 mm off the PCB edge |

- **Tongue relief:** the lid's outer skirt fits closely around the body's rim. Behind each
  detent groove the rim is cut back 0.3 mm, so the wall can flex outward as the bump passes.
- **Wall shape:** above the jacks, the side walls slope at 45° up to the 9 mm top. That keeps
  the lid's fit and stiffens the thin I/O wall.

All of this was modelled and checked in Fusion. There is zero interference between the body
and every board, satellite, pin and the lid. The lid and body only touch where the lid sits
on the rim, and at the six anti-rattle ribs (0.1 mm by design).

## First print: what to check

- **Pins:** they push through the board and boss with firm thumb pressure, and hold the board
  without rattling. Too tight: open the lip to Ø3.4. Too loose: shorten the shank so the
  board is clamped.
- **Lid:** it clicks on and pulls off by hand, without forcing. Adjust the bump height
  (0.8 mm) to suit. The first print's 0.5 mm bumps held the lid but didn't click.
  The lid shouldn't rock or shift sideways once seated; the 0.8 mm print still had 0.4 mm of
  side play. If the ribs make it hard to seat, shave them with a knife or sand them down.
- **I/O:**
  - Every jack nose sits in its cutout.
  - A USB-C cable seats fully.
  - The power switch moves freely.
- **Controls:** every control's bushing passes through the lid with room for its washer and
  nut.

The side walls carry no labels yet. Debossed labels for the jacks are a planned follow-up.

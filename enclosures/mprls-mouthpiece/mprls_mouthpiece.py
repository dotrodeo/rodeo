#!/usr/bin/env python3
"""Breath mouthpiece that snaps onto the Adafruit MPRLS ported pressure sensor breakout.

Copyright (c) 2026 DOT RODEO LLC

Board frame (the "assembly" frame of the STEP): origin at the lower-left corner of the
breakout's EagleCAD outline, X along the 7-pin header, Y away from it, Z up out of the
component side. The PCB's top surface is Z = 0.

All board numbers below come from Adafruit's published board file
(github.com/adafruit/Adafruit-MPRLS-Pressure-Sensor-Breakout-PCB, "Adafruit MPR pressure
sensor.brd"), and the sensor's port height from Honeywell's MPR series datasheet
(long port, silicone gel: 5.8 mm seated height, 2.5 mm port, ~3.7 mm of exposed port).

Run:
    python3 mprls_mouthpiece.py            # writes the STEP, the print-oriented STL and 3MF
    python3 mprls_mouthpiece.py --check    # also checks clearance against a board model
    python3 mprls_mouthpiece.py --render   # also renders the PNG previews (needs matplotlib)

Needs CadQuery 2.x (pip install cadquery). The check and renders need trimesh too.
"""

import argparse
import math
import os
import sys

import cadquery as cq

HERE = os.path.dirname(os.path.abspath(__file__))
NAME = "mprls-mouthpiece"

# ---------------------------------------------------------------------------------------
# The board (from the .brd)
# ---------------------------------------------------------------------------------------
BOARD_W = 17.78          # outline X
BOARD_H = 16.51          # outline Y
PCB_T = 1.6
HOLES = [(2.54, 13.97), (15.24, 13.97)]   # 2.5 mm plated, 4 mm keep-out ring on silk
HOLE_D = 2.5
HOLE_KEEPOUT_D = 4.0
PORT_XY = (8.95, 8.91)   # MPR package at (8.89, 8.89) R270; its port circle is offset
PORT_OD = 2.5
SENSOR_BODY = 5.0        # square ceramic body, centred on the port
SENSOR_BODY_H = 2.2      # seated body height (datasheet 2.18 for silicone gel)
PORT_TOP_Z = 5.8         # seated height of the port's tip
HEADER_Y = 2.54          # 1x7 header row, 0.1" pitch, centred on X = 8.89
HEADER_PAD_D = 1.778
TALLEST_SMD = 1.3        # 0805 caps and SOT-23 regulator

# ---------------------------------------------------------------------------------------
# The adapter
# ---------------------------------------------------------------------------------------
CAP_Z0 = 3.0             # underside of the cap: 0.8 mm over the sensor body
CAP_Y0 = 4.8             # cap starts here, leaving the header row and its pads open
TOP_Z = 11.6             # flat top: the print bed
PORT_BORE_D = 2.55       # prints ~2.45-2.5: a press fit on the steel port. Ream to 2.5 if tight.
PORT_BORE_TOP = 6.2      # bore stops 0.4 mm above the port's tip, so the port never bottoms
PORT_LEADIN = 0.4
TAP_D = 1.6              # from the top of the port bore up into the duct
DUCT_W = 5.0             # duct from the sensor to the mouthpiece
DUCT_Z = (6.8, 9.8)

STANDOFF_D = 3.8         # rests on the plated ring around each mounting hole

# Snap clips: a tall, thin plate down each long edge, fixed at the mouthpiece end and free
# at the header end, with the hook under the board at the free end. The plate bends
# sideways (about Z), so it bends along the print layers, never across them.
CLIP_Y_FREE = 5.2        # free end, clear of the header row (pads end at Y = 3.4)
CLIP_Y_ROOT = 16.9       # the plate is fused to the mouthpiece's side from here...
CLIP_Y_END = 20.0        # ...to here
CLIP_T_FREE = 1.2        # plate thickness (X) at the free end
CLIP_T_ROOT = 1.7        # and at the root: the taper spreads the strain
CLIP_GAP = 0.1           # plate's inner face to the board edge
SLOT = 0.6               # the cap is pulled in this far beside each plate
HOOK = 0.5               # how far the hook reaches under the board
HOOK_Y = (CLIP_Y_FREE, 7.6)
HOOK_SLACK = 0.05        # catch face below the board's underside
HOOK_RAMP_H = 1.4

MP_LEN = 32.0            # mouthpiece, beyond the board's top edge
MP_TIP_W = 18.0
MP_TIP_H = 7.0
MP_TIP_ROUND = 0.8     # the lip end rounds in by this much
MP_IN_START = (6.0, 3.0)  # inner channel where it meets the duct (W, H)
MP_IN_TIP = (13.0, 3.4)
VENT_D = 1.5             # bleed vents: two, through the underside, also drain condensation
VENT_Y = 7.0             # from the board's top edge
VENT_DX = 2.3


def box(x0, x1, y0, y1, z0, z1):
    return (cq.Workplane("XY")
            .box(x1 - x0, y1 - y0, z1 - z0, centered=False)
            .translate((x0, y0, z0)))


def cyl_z(x, y, d, z0, z1):
    return cq.Workplane("XY").circle(d / 2).extrude(z1 - z0).translate((x, y, z0))


def loft_y(y0, sections, cx, ruled=False):
    """Loft along +Y through sections [(dy, kind, (w, h), zc)], kind "rect" or "slot".

    A slot is a stadium with its flat sides on top and bottom, so the mouthpiece's top stays
    flat on the bed.
    """
    # xDir = -X so that the plane's local y is +Z (normal +Y).
    plane = cq.Plane(origin=(0, y0, 0), xDir=(-1, 0, 0), normal=(0, 1, 0))
    wp = cq.Workplane(plane)
    prev_dy, prev_zc = 0.0, 0.0
    for i, (dy, kind, (w, h), zc) in enumerate(sections):
        if i == 0:
            wp = wp.workplane(offset=dy).center(-cx, zc)
        else:
            wp = wp.workplane(offset=dy - prev_dy).center(0, zc - prev_zc)
        wp = wp.rect(w, h) if kind == "rect" else wp.slot2D(w, h)
        prev_dy, prev_zc = dy, zc
    return wp.loft(ruled=ruled)


def add_clips(body):
    """Cut the slots beside the cap and add the two clip plates with their hooks."""
    hook_catch = -PCB_T - HOOK_SLACK
    z0 = hook_catch - HOOK_RAMP_H
    zh = TOP_Z - z0
    for side in (-1, 1):
        # Work on the left side (board edge at X = 0) and mirror for the right.
        slot = box(-10, SLOT, CAP_Y0 - 1, CLIP_Y_ROOT, -10, TOP_Z + 1)
        xi = -CLIP_GAP
        plate = (cq.Workplane("XY")
                 .polyline([(xi, CLIP_Y_FREE), (xi, CLIP_Y_END),
                            (xi - CLIP_T_ROOT, CLIP_Y_END), (xi - CLIP_T_ROOT, CLIP_Y_ROOT),
                            (xi - CLIP_T_FREE, CLIP_Y_FREE)]).close()
                 .extrude(zh).translate((0, 0, z0)))
        root = box(xi - 0.01, SLOT + 1.0, CLIP_Y_ROOT, CLIP_Y_END, z0, TOP_Z)
        # Round the inside corner where the slot ends, so the root has no notch.
        fillet = (cyl_z(xi + (SLOT - xi) / 2, CLIP_Y_ROOT, SLOT - xi, z0, TOP_Z))
        hook = (cq.Workplane("XZ")
                .polyline([(xi, hook_catch), (HOOK, hook_catch), (xi, z0)]).close()
                .extrude(-(HOOK_Y[1] - HOOK_Y[0])).translate((0, HOOK_Y[0], 0)))
        clip = plate.union(root).union(hook)
        if side > 0:
            slot = slot.mirror("YZ", (BOARD_W / 2, 0, 0))
            clip = clip.mirror("YZ", (BOARD_W / 2, 0, 0))
            fillet = fillet.mirror("YZ", (BOARD_W / 2, 0, 0))
        body = body.cut(slot.cut(fillet)).union(clip)
    return body


def build():
    cx = BOARD_W / 2
    # --- cap over the sensor -----------------------------------------------------------
    cap = box(0, BOARD_W, CAP_Y0, BOARD_H, CAP_Z0, TOP_Z)

    # Feet on the mounting-hole rings. They set the height; the port bore locates.
    for hx, hy in HOLES:
        cap = cap.union(cyl_z(hx, hy, STANDOFF_D, 0, CAP_Z0 + 0.01))

    # --- mouthpiece ---------------------------------------------------------------------
    start_h = TOP_Z - CAP_Z0
    tip_zc = TOP_Z - MP_TIP_H / 2
    r = MP_TIP_ROUND
    outer = loft_y(BOARD_H, [
        (0, "rect", (BOARD_W, start_h), CAP_Z0 + start_h / 2),
        (MP_LEN - r, "slot", (MP_TIP_W, MP_TIP_H), tip_zc),
    ], cx)
    # The lip end: a ruled, faceted round-over (a fillet here tessellates with cracks).
    steps = 4
    lip = []
    for i in range(steps + 1):
        a = (math.pi / 2) * i / steps
        dy, inset = r * math.sin(a), r * (1 - math.cos(a))
        lip.append((MP_LEN - r + dy, "slot", (MP_TIP_W - 2 * inset, MP_TIP_H - 2 * inset), tip_zc))
    lip[-1] = (MP_LEN, "slot", (MP_TIP_W - 2 * r * 0.85, MP_TIP_H - 2 * r * 0.85), tip_zc)
    outer = outer.union(loft_y(BOARD_H, lip, cx, ruled=True))
    body = cap.union(outer)
    body = add_clips(body)

    duct_zc = sum(DUCT_Z) / 2
    inner = loft_y(BOARD_H - 0.01, [
        (0, "rect", MP_IN_START, duct_zc),
        (MP_LEN + 0.02, "slot", MP_IN_TIP, tip_zc),
    ], cx)
    body = body.cut(inner)

    # --- air path to the sensor -------------------------------------------------------
    px, py = PORT_XY
    duct = (box(px - DUCT_W / 2, px + DUCT_W / 2, py, BOARD_H + 0.5, *DUCT_Z)
            .union(cyl_z(px, py, DUCT_W, *DUCT_Z)))
    body = body.cut(duct)
    body = body.cut(cyl_z(px, py, TAP_D, PORT_BORE_TOP - 0.01, DUCT_Z[0] + 0.01))
    bore = cyl_z(px, py, PORT_BORE_D, CAP_Z0 - 0.01, PORT_BORE_TOP)
    leadin = (cq.Workplane("XY").circle(PORT_BORE_D / 2 + PORT_LEADIN)
              .workplane(offset=PORT_LEADIN).circle(PORT_BORE_D / 2).loft()
              .translate((px, py, CAP_Z0 - 0.001)))
    body = body.cut(bore).cut(leadin)

    # Bleed vents through the mouthpiece's underside.
    for dx in (-VENT_DX, VENT_DX):
        body = body.cut(cyl_z(cx + dx, BOARD_H + VENT_Y, VENT_D, CAP_Z0 - 5, duct_zc))
    return body


def board_model():
    """Simplified breakout, for the clearance check and the renders."""
    r = 2.54
    pcb = (cq.Workplane("XY").sketch()
           .push([(BOARD_W / 2, BOARD_H / 2)]).rect(BOARD_W, BOARD_H)
           .reset().vertices().fillet(r)
           .finalize().extrude(-PCB_T))
    for hx, hy in HOLES:
        pcb = pcb.cut(cyl_z(hx, hy, HOLE_D, -PCB_T - 1, 1))
    px, py = PORT_XY
    s = SENSOR_BODY / 2
    sensor = box(px - s, px + s, py - s, py + s, 0, SENSOR_BODY_H)
    port = cyl_z(px, py, PORT_OD, SENSOR_BODY_H, PORT_TOP_Z)
    # The two tallest neighbours and the regulator, as blocks.
    parts = [box(1.5, 3.6, 6.8, 9.7, 0, 1.1),        # U2 SOT-23-5
             box(1.5, 3.6, 10.1, 11.5, 0, TALLEST_SMD),  # C3 0805
             box(1.3, 3.3, 5.0, 6.4, 0, TALLEST_SMD),    # C2 0805
             box(12.8, 16.2, 8.9, 10.7, 0, 0.6),         # R3 resistor pack
             box(13.2, 14.8, 5.8, 7.2, 0, 1.0)]          # Q2 SOT-363
    # Header: plastic below, pins through, short stubs above.
    hdr = box(0, BOARD_W, HEADER_Y - 1.27, HEADER_Y + 1.27, -PCB_T - 2.5, -PCB_T)
    for i in range(7):
        x = BOARD_W / 2 + (i - 3) * 2.54
        hdr = hdr.union(box(x - 0.32, x + 0.32, HEADER_Y - 0.32, HEADER_Y + 0.32,
                            -PCB_T - 2.5 - 6, 1.5))
    b = pcb.union(sensor).union(port).union(hdr)
    for p in parts:
        b = b.union(p)
    return b


def print_oriented(body):
    """Flat top face down on the bed."""
    flipped = body.rotate((0, 0, 0), (0, 1, 0), 180)
    fb = flipped.val().BoundingBox()
    return flipped.translate((-fb.xmin, -fb.ymin, -fb.zmin))


def check(body, board):
    """Intersection volume with the board, and the clearance numbers that matter."""
    inter = body.intersect(board)
    vol = sum(s.Volume() for s in inter.solids().vals()) if inter.solids().size() else 0.0
    print(f"adapter ∩ board volume: {vol:.4f} mm³ (want 0)")
    print(f"cap over sensor body: {CAP_Z0 - SENSOR_BODY_H:.2f} mm")
    print(f"cap over tallest SMD: {CAP_Z0 - TALLEST_SMD:.2f} mm")
    print(f"port engagement: {PORT_TOP_Z - CAP_Z0:.2f} mm, port tip to bore end: "
          f"{PORT_BORE_TOP - PORT_TOP_Z:.2f} mm")
    print(f"cap edge to header pad edge: {CAP_Y0 - (HEADER_Y + HEADER_PAD_D / 2):.2f} mm")
    flex = CLIP_Y_ROOT - sum(HOOK_Y) / 2
    strain = 1.5 * CLIP_T_ROOT * (HOOK + CLIP_GAP) / flex ** 2
    print(f"snap clip: {flex:.1f} mm from root to hook, peak strain {strain * 100:.1f} %, "
          f"along the layers (PETG is fine below ~4 %)")
    bb = body.val().BoundingBox()
    print(f"adapter size: {bb.xlen:.1f} x {bb.ylen:.1f} x {bb.zlen:.1f} mm")
    return vol < 1e-3


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--check", action="store_true")
    ap.add_argument("--render", action="store_true")
    args = ap.parse_args()

    body = build()
    cq.exporters.export(body, os.path.join(HERE, f"{NAME}.step"))
    flat = print_oriented(body)
    cq.exporters.export(flat, os.path.join(HERE, f"{NAME}.stl"),
                        tolerance=0.01, angularTolerance=0.1)
    try:
        cq.exporters.export(flat, os.path.join(HERE, f"{NAME}.3mf"),
                            tolerance=0.01, angularTolerance=0.1)
    except Exception as e:  # older CadQuery has no 3MF writer
        print(f"skipped 3MF: {e}")
    print("wrote STEP, STL, 3MF")

    ok = True
    if args.check or args.render:
        board = board_model()
        ok = check(body, board)
    if args.render:
        sys.path.insert(0, HERE)
        from render import render_all
        render_all(body, board, HERE)
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()

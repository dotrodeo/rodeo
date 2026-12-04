"""Preview renders for the MPRLS mouthpiece (called by mprls_mouthpiece.py --render).

Copyright (c) 2026 DOT RODEO LLC

A small z-buffered rasteriser in numpy, saved through matplotlib, so it runs anywhere CadQuery does.
"""

import os
import tempfile

import cadquery as cq
import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt  # noqa: E402
import numpy as np  # noqa: E402
import trimesh  # noqa: E402

ADAPTER = np.array([0.93, 0.55, 0.20])   # printed part
PCB = np.array([0.10, 0.20, 0.55])
METAL = np.array([0.75, 0.75, 0.78])


def to_mesh(shape):
    f = tempfile.mktemp(suffix=".stl")
    cq.exporters.export(shape, f, tolerance=0.02, angularTolerance=0.15)
    m = trimesh.load(f)
    os.unlink(f)
    return m


def look(elev, azim):
    """Camera basis: right, up, toward-viewer."""
    e, a = np.radians(elev), np.radians(azim)
    fwd = np.array([np.cos(e) * np.cos(a), np.cos(e) * np.sin(a), np.sin(e)])
    right = np.cross([0, 0, 1], fwd)
    if np.linalg.norm(right) < 1e-6:
        right = np.array([0, 1, 0])
    right /= np.linalg.norm(right)
    return right, np.cross(fwd, right), fwd


def raster(parts, elev, azim, size=(1600, 1200), margin=0.08):
    """Z-buffered orthographic rasteriser with Lambert shading. Returns an RGB array."""
    right, up, fwd = look(elev, azim)
    light = 0.55 * fwd + 0.45 * up + 0.35 * right
    light /= np.linalg.norm(light)
    allv = np.vstack([m.vertices for m, _ in parts])
    P = np.stack([allv @ right, allv @ up], 1)
    lo, hi = P.min(0), P.max(0)
    W, H = size
    scale = (1 - 2 * margin) * min(W / (hi - lo)[0], H / (hi - lo)[1])
    off = np.array([W, H]) / 2 - scale * (lo + hi) / 2
    img = np.ones((H, W, 3))
    zbuf = np.full((H, W), -np.inf)
    for mesh, color in parts:
        v = mesh.vertices
        sx = v @ right * scale + off[0]
        sy = H - (v @ up * scale + off[1])
        sz = v @ fwd
        n = mesh.face_normals
        facing = n @ fwd
        shade = 0.30 + 0.55 * np.abs(n @ light) + 0.15 * np.abs(facing)
        for fi, (i, j, k) in enumerate(mesh.faces):
            xs, ys, zs = sx[[i, j, k]], sy[[i, j, k]], sz[[i, j, k]]
            x0, x1 = int(max(np.floor(xs.min()), 0)), int(min(np.ceil(xs.max()), W - 1))
            y0, y1 = int(max(np.floor(ys.min()), 0)), int(min(np.ceil(ys.max()), H - 1))
            if x1 < x0 or y1 < y0:
                continue
            gx, gy = np.meshgrid(np.arange(x0, x1 + 1) + 0.5, np.arange(y0, y1 + 1) + 0.5)
            d = (ys[1] - ys[2]) * (xs[0] - xs[2]) + (xs[2] - xs[1]) * (ys[0] - ys[2])
            if abs(d) < 1e-12:
                continue
            l0 = ((ys[1] - ys[2]) * (gx - xs[2]) + (xs[2] - xs[1]) * (gy - ys[2])) / d
            l1 = ((ys[2] - ys[0]) * (gx - xs[2]) + (xs[0] - xs[2]) * (gy - ys[2])) / d
            l2 = 1 - l0 - l1
            inside = (l0 >= -1e-6) & (l1 >= -1e-6) & (l2 >= -1e-6)
            if not inside.any():
                continue
            z = l0 * zs[0] + l1 * zs[1] + l2 * zs[2]
            zb = zbuf[y0:y1 + 1, x0:x1 + 1]
            win = inside & (z > zb)
            zb[win] = z[win]
            img[y0:y1 + 1, x0:x1 + 1][win] = np.clip(color * shade[fi], 0, 1)
    # Dark outline where depth jumps, so edges read.
    dz = np.zeros_like(zbuf)
    zf = np.where(np.isfinite(zbuf), zbuf, -1e3)
    dz[1:, :] = np.maximum(dz[1:, :], np.abs(np.diff(zf, axis=0)))
    dz[:, 1:] = np.maximum(dz[:, 1:], np.abs(np.diff(zf, axis=1)))
    img[dz > 0.6] *= 0.35
    return img


def view(parts, path, elev, azim, title):
    img = raster(parts, elev, azim)
    fig = plt.figure(figsize=(8, 6.4), dpi=200)
    ax = fig.add_axes([0, 0, 1, 0.94])
    ax.imshow(img, interpolation="lanczos")
    ax.set_axis_off()
    fig.suptitle(title, fontsize=11, y=0.985)
    fig.savefig(path, facecolor="white")
    plt.close(fig)
    print(f"rendered {os.path.basename(path)}")


def render_all(body, board, outdir):
    import mprls_mouthpiece as m

    port = (cq.Workplane("XY").circle(m.PORT_OD / 2)
            .extrude(m.PORT_TOP_Z - m.SENSOR_BODY_H)
            .translate((*m.PORT_XY, m.SENSOR_BODY_H)))
    pcb_only = board.cut(port)
    a, b, p = to_mesh(body), to_mesh(pcb_only), to_mesh(port)
    rdir = os.path.join(outdir, "renders")
    os.makedirs(rdir, exist_ok=True)

    view([(a, ADAPTER), (b, PCB), (p, METAL)], os.path.join(rdir, "assembled.png"),
         28, -60, "Snapped onto the MPRLS breakout (header row left open)")
    view([(a, ADAPTER), (b, PCB), (p, METAL)], os.path.join(rdir, "assembled-underside.png"),
         -30, -120, "Underside: snap hooks catch the board's edges")
    view([(a, ADAPTER)], os.path.join(rdir, "adapter-underside.png"),
         -45, -60, "Port bore, standoff pegs and snap arms")

    # Section through the port, along the air path.
    # Stepped: through the port over the board, through one bleed vent beyond it.
    cut = (cq.Workplane("XY").box(40, 60, 60).translate((m.PORT_XY[0] - 20, m.BOARD_H - 30, 0))
           .union(cq.Workplane("XY").box(40, 60, 60)
                  .translate((m.BOARD_W / 2 - m.VENT_DX - 20, m.BOARD_H + 30, 0))))
    view([(to_mesh(body.cut(cut)), ADAPTER), (to_mesh(pcb_only.cut(cut)), PCB),
          (to_mesh(port.cut(cut)), METAL)],
         os.path.join(rdir, "section.png"), 0, 180,
         "Section: lip opening, bleed vent, duct, tap and port bore")

    flat = m.print_oriented(body)
    view([(to_mesh(flat), ADAPTER)], os.path.join(rdir, "print-orientation.png"),
         25, -50, "Print orientation: flat top on the bed, no supports")

#!/usr/bin/env python3
# Copyright (c) 2026 DOT RODEO LLC
"""Batch product-photo pipeline: consistent colour, cutout, geometry, framing.

One run processes a whole set so the results match each other:

  1. Load (EXIF rotation applied, embedded ICC profile such as Display P3
     converted to sRGB).
  2. Cut the subject out with rembg.
  3. Measure a neutral in every shot (the backdrop around the subject, or a
     gray card box) and scale R, G, B so it lands on one shared neutral level.
     That fixes white balance and exposure together, identically per shot.
  4. Straighten: `level` rotates the subject square to the frame; `flat`
     also removes perspective (for top-down shots of flat boards), optionally
     forcing the board's true aspect ratio.
  5. Frame every crop the same way (same fill, or the same pixel scale across
     the set) and export a transparent master plus JPEGs per aspect ratio.
  6. Write a QC overlay per shot, a contact sheet and report.json.

`video` does the same for a turntable clip of one board: cut out every frame,
level the camera's roll, centre the board, match a still's colour, loop the turn.

Usage:
  product_photo.py process IN... -o OUT [options]
  product_photo.py video clip.mp4 -o OUT --board 90x112 --radius 4 --ref master/IMG.png
  product_photo.py process photos/*.jpg -o out --geometry flat --aspect 20:100
Run `product_photo.py process -h` for every option.
"""

from __future__ import annotations

import argparse
import io
import json
import math
import sys
from dataclasses import dataclass, field
from pathlib import Path

import cv2
import numpy as np
from PIL import Image, ImageCms, ImageDraw, ImageFont, ImageOps

try:  # iPhone HEIC support, optional
    from pillow_heif import register_heif_opener

    register_heif_opener()
except ImportError:
    pass

DEFAULT_FORMATS = "square=2048x2048,portrait=1080x1350,landscape=1920x1080"
IMAGE_EXTS = {".jpg", ".jpeg", ".png", ".tif", ".tiff", ".heic", ".webp"}


# ---------------------------------------------------------------- colour math

def srgb_to_linear(x: np.ndarray) -> np.ndarray:
    return np.where(x <= 0.04045, x / 12.92, ((x + 0.055) / 1.055) ** 2.4)


def linear_to_srgb(x: np.ndarray) -> np.ndarray:
    x = np.clip(x, 0.0, 1.0)
    return np.where(x <= 0.0031308, x * 12.92, 1.055 * np.power(x, 1 / 2.4) - 0.055)


def luminance(lin: np.ndarray) -> np.ndarray:
    return lin[..., 0] * 0.2126 + lin[..., 1] * 0.7152 + lin[..., 2] * 0.0722


def parse_color(s: str) -> tuple[int, int, int] | None:
    s = s.strip().lower()
    if s in ("transparent", "none"):
        return None
    if s == "white":
        return (255, 255, 255)
    if s == "black":
        return (0, 0, 0)
    s = s.lstrip("#")
    if len(s) != 6:
        raise argparse.ArgumentTypeError(f"bad colour {s!r}; use white, transparent or #rrggbb")
    return tuple(int(s[i:i + 2], 16) for i in (0, 2, 4))  # type: ignore[return-value]


# ---------------------------------------------------------------- loading

def load_srgb(path: Path) -> np.ndarray:
    """Return an HxWx3 float32 sRGB image in 0..1, upright, converted to sRGB."""
    im = Image.open(path)
    im = ImageOps.exif_transpose(im)
    if im.mode in ("I;16", "I;16B", "I;16L", "I") or path.suffix.lower() in (".tif", ".tiff"):
        arr = cv2.imread(str(path), cv2.IMREAD_COLOR | cv2.IMREAD_ANYDEPTH)
        if arr is not None:
            arr = cv2.cvtColor(arr, cv2.COLOR_BGR2RGB)
            scale = 65535.0 if arr.dtype == np.uint16 else 255.0
            return (arr.astype(np.float32) / scale).clip(0, 1)
    icc = im.info.get("icc_profile")
    im = im.convert("RGB")
    if icc:
        try:
            src = ImageCms.ImageCmsProfile(io.BytesIO(icc))
            dst = ImageCms.createProfile("sRGB")
            im = ImageCms.profileToProfile(im, src, dst, outputMode="RGB")
        except Exception as e:  # noqa: BLE001 - a broken profile shouldn't stop the batch
            print(f"  warning: {path.name}: ignoring ICC profile ({e})", file=sys.stderr)
    return np.asarray(im, dtype=np.float32) / 255.0


# ---------------------------------------------------------------- cutout

_sessions: dict[str, object] = {}


def subject_mask(srgb: np.ndarray, model: str, max_side: int) -> np.ndarray:
    """Float 0..1 alpha for the subject, full resolution."""
    from rembg import new_session, remove

    if model not in _sessions:
        _sessions[model] = new_session(model)
    h, w = srgb.shape[:2]
    s = min(1.0, max_side / max(h, w))
    small = cv2.resize(srgb, (round(w * s), round(h * s)), interpolation=cv2.INTER_AREA) if s < 1 else srgb
    pil = Image.fromarray((small * 255).round().astype(np.uint8))
    m = remove(pil, session=_sessions[model], only_mask=True, post_process_mask=False)
    m = np.asarray(m, dtype=np.float32) / 255.0
    if m.shape[:2] != (h, w):
        m = cv2.resize(m, (w, h), interpolation=cv2.INTER_CUBIC).clip(0, 1)
    return clean_mask(m)


_DEBUG_HOLES = bool(__import__("os").environ.get("PP_DEBUG_HOLES"))
_DEBUG_HOLES_ALL = __import__("os").environ.get("PP_DEBUG_HOLES") == "all"


def _enclosed(binary: np.ndarray) -> np.ndarray:
    """Background pixels fully enclosed by the subject (don't reach the frame edge)."""
    _, labels = cv2.connectedComponents((1 - binary).astype(np.uint8), connectivity=4)
    edge_labels = np.unique(np.concatenate([labels[0], labels[-1], labels[:, 0], labels[:, -1]]))
    return ~(np.isin(labels, edge_labels[edge_labels > 0]) | (binary == 1))


def resolve_holes(alpha: np.ndarray, srgb: np.ndarray, backdrop_srgb: np.ndarray, mode: str,
                  tol: float = 0.12) -> tuple[np.ndarray, int]:
    """Decide what's a real see-through hole (mounting holes, cutouts) and what's a
    gap the model left in the board.

    A gap the model left that shows the subject, not the backdrop, is filled. A
    round, backdrop-coloured opening inside the subject is cut out even when the
    model missed it. `keep` leaves the model's holes as they are; `fill` closes
    every enclosed gap. Returns the new alpha and the number of real holes."""
    if mode == "keep":
        return alpha, 0
    binary = (alpha > 0.5).astype(np.uint8)
    enclosed = _enclosed(binary)
    out = alpha.copy()
    if mode == "fill":
        if enclosed.any():
            out[cv2.dilate(enclosed.astype(np.uint8), np.ones((5, 5), np.uint8)) > 0] = 1.0
        return out, 0
    # mode == "auto": find round openings with a circle transform, then keep the ones
    # that look straight through to the backdrop. A hole shows the backdrop's
    # colour, usually darker because the board shades it, with a crisp round edge,
    # set in board. Encoder shafts and knob tops are round and gray too, but sit in
    # a metal body; square pads have corners outside the circle.
    lum = srgb.mean(axis=2)
    bg_lum = float(np.mean(backdrop_srgb))
    chroma_off = np.abs((srgb - lum[..., None]) - (backdrop_srgb - bg_lum)).max(axis=2)
    neutral = chroma_off < tol / 2
    holeish = neutral & (lum > 0.35 * bg_lum) & (lum < 1.15 * bg_lum)
    metal = neutral & (lum > 0.45 * bg_lum)
    solid = binary.astype(bool) | enclosed
    ys, xs = np.nonzero(solid)
    if len(xs) == 0:
        return alpha, 0
    size = max(np.ptp(xs), np.ptp(ys))
    x0, y0 = xs.min(), ys.min()
    sc = min(1.0, 1500 / max(1, size))  # find circles at ~1500 px for speed
    crop = lum[y0:ys.max() + 1, x0:xs.max() + 1]
    small = cv2.resize((crop * 255).astype(np.uint8), None, fx=sc, fy=sc, interpolation=cv2.INTER_AREA)
    small = cv2.GaussianBlur(small, (5, 5), 1.2)
    rmin, rmax = max(4, int(0.006 * size * sc)), max(6, int(0.06 * size * sc))
    circles = cv2.HoughCircles(small, cv2.HOUGH_GRADIENT, dp=1.2, minDist=rmin,
                               param1=120, param2=22, minRadius=rmin, maxRadius=rmax)
    real = np.zeros_like(binary)
    found = 0
    H, W = alpha.shape
    yy, xx = np.ogrid[:H, :W]
    for cx, cy, r in ([] if circles is None else circles[0]):
        cx, cy, r = cx / sc + x0, cy / sc + y0, r / sc
        bx0, bx1 = int(max(0, cx - 1.6 * r)), int(min(W, cx + 1.6 * r + 1))
        by0, by1 = int(max(0, cy - 1.6 * r)), int(min(H, cy + 1.6 * r + 1))
        if real[int(cy), int(cx)] if 0 <= int(cy) < H and 0 <= int(cx) < W else True:
            continue  # already have this one
        # the transform often finds a circle inside the hole: grow it to the edge
        bx0, bx1 = int(max(0, cx - 2.2 * r)), int(min(W, cx + 2.2 * r + 1))
        by0, by1 = int(max(0, cy - 2.2 * r)), int(min(H, cy + 2.2 * r + 1))
        d = np.sqrt((xx[:, bx0:bx1] - cx) ** 2 + (yy[by0:by1] - cy) ** 2)
        lw = lum[by0:by1, bx0:bx1]
        c0 = d < 0.6 * r
        if c0.any():
            c_med = float(np.median(lw[c0]))
            for k in np.arange(0.9, 1.6, 0.05):
                band = (d >= k * r) & (d < (k + 0.05) * r)
                if band.any() and (np.abs(lw[band] - c_med) < 0.08).mean() < 0.5:
                    r = r * max(1.0, k)
                    break
        hw, mw = holeish[by0:by1, bx0:bx1], metal[by0:by1, bx0:bx1]
        sw = solid[by0:by1, bx0:bx1]
        core, inner = d < 0.6 * r, (d > 0.7 * r) & (d < 0.9 * r)
        outer = (d > 1.1 * r) & (d < 1.3 * r) & sw
        ring = (d > 1.25 * r) & (d < 1.6 * r) & sw
        n_out = ((d > 1.1 * r) & (d < 1.3 * r)).sum()
        if not core.any() or outer.sum() < 0.5 * max(1, n_out) or ring.sum() < 10:
            continue  # mostly off the board
        # crisp round edge: just outside the circle the board (black solder mask,
        # white silkscreen or a gold ring) differs clearly from the opening
        c_lum = float(np.median(lw[core]))
        same_out = (np.abs(lw[outer] - c_lum) < 0.08).mean()
        ring_gap = abs(float(np.median(lw[ring])) - c_lum)
        ok = (hw[core].mean() > 0.85 and lw[core].std() < 0.085 and hw[inner].mean() > 0.6
              and same_out < 0.05 and ring_gap > 0.12)
        if _DEBUG_HOLES and (hw[core].mean() > 0.85 or _DEBUG_HOLES_ALL):
            print(f"    circle ({cx:.0f},{cy:.0f}) r={r:.0f} core={hw[core].mean():.2f} std={lw[core].std():.3f} "
                  f"inner={hw[inner].mean():.2f} same_out={same_out:.2f} ring_gap={ring_gap:.2f} "
                  f"-> {'HOLE' if ok else 'no'}")
        if not ok:
            continue
        disc = (d < 0.95 * r) | ((d < 1.1 * r) & hw)
        real[by0:by1, bx0:bx1] |= disc.astype(np.uint8)
        found += 1
    # Second pass for openings that match the backdrop exactly (a bright sweep seen
    # straight through): blobs of backdrop colour inside the subject, round and
    # backdrop-coloured right through the middle. Catches what the circle
    # transform misses on clean, evenly lit shots.
    exact = (np.abs(srgb - backdrop_srgb).max(axis=2) < tol) & solid
    cand = cv2.morphologyEx((exact | enclosed).astype(np.uint8), cv2.MORPH_OPEN, np.ones((3, 3), np.uint8))
    n, labels, stats, _ = cv2.connectedComponentsWithStats(cand, 8)
    min_area, max_area = math.pi * (0.01 * size) ** 2, 0.03 * solid.sum()
    for i in range(1, n):
        if not (min_area <= stats[i, cv2.CC_STAT_AREA] <= max_area):
            continue
        comp = labels == i
        if real[comp].any():
            continue  # the circle pass already has it
        cs, _ = cv2.findContours(comp.astype(np.uint8), cv2.RETR_EXTERNAL, cv2.CHAIN_APPROX_NONE)
        c = max(cs, key=cv2.contourArea)
        (ccx, ccy), cr = cv2.minEnclosingCircle(c)
        if cv2.contourArea(c) < 0.75 * math.pi * cr * cr:
            continue  # not round: silkscreen boxes, lettering
        core = np.zeros_like(binary)
        cv2.circle(core, (int(ccx), int(ccy)), max(1, int(0.5 * cr)), 1, -1)
        if exact[core > 0].mean() < 0.85:
            continue  # a bold white "O" isn't backdrop-coloured in the middle
        real |= comp.astype(np.uint8)
        found += 1
    # fill every enclosed gap that isn't a real hole, then open the real ones
    fill = enclosed & ~real.astype(bool)
    if fill.any():
        out[cv2.dilate(fill.astype(np.uint8), np.ones((5, 5), np.uint8)) > 0] = 1.0
    nreal = found
    if real.any():
        soft = cv2.GaussianBlur(cv2.dilate(real, np.ones((3, 3), np.uint8)).astype(np.float32), (0, 0), 1.0)
        out = np.minimum(out, 1 - soft)
    return out, nreal


def sample_backdrop(lin: np.ndarray, alpha: np.ndarray) -> np.ndarray | None:
    """Linear RGB of the backdrop around the subject (its lit part, not the shadow)."""
    h, w = alpha.shape
    solid = (alpha > 0.02).astype(np.uint8)
    pad = max(9, int(0.02 * max(h, w))) | 1
    near = cv2.dilate(solid, np.ones((pad, pad), np.uint8))
    bg = lin[near == 0]
    if bg.shape[0] < 1000:
        return None
    lum = luminance(bg)
    lo, hi = np.percentile(lum, [50, 98])
    return np.median(bg[(lum >= lo) & (lum <= hi)], axis=0)


def clean_mask(alpha: np.ndarray) -> np.ndarray:
    """Drop specks: keep components at least 2% of the largest one."""
    a = alpha.copy()
    a[a < 0.04] = 0
    binary = (a > 0.5).astype(np.uint8)
    n, labels, stats, _ = cv2.connectedComponentsWithStats(binary, 8)
    if n <= 1:
        return a
    areas = stats[1:, cv2.CC_STAT_AREA]
    keep = np.zeros(n, bool)
    keep[1:] = areas >= 0.02 * areas.max()
    solid = keep[labels].astype(np.uint8)
    # semi-transparent edge pixels belong to a kept component if they touch it
    near = cv2.dilate(solid, np.ones((7, 7), np.uint8))
    a[near == 0] = 0
    return a


# ---------------------------------------------------------------- neutral / colour

@dataclass
class Shot:
    path: Path
    name: str
    lin: np.ndarray | None = None  # linear RGB
    alpha: np.ndarray | None = None
    neutral: np.ndarray | None = None  # linear RGB of the neutral sample
    neutral_src: str = ""
    gains: list[float] = field(default_factory=list)
    angle: float = 0.0
    quad: list[list[float]] | None = None
    warnings: list[str] = field(default_factory=list)
    cut: np.ndarray | None = None  # RGBA float, cropped to subject, colour-corrected sRGB
    backdrop: np.ndarray | None = None  # corrected backdrop colour in linear
    backdrop_raw: np.ndarray | None = None  # backdrop colour as shot, linear
    holes: int = 0  # real see-through holes found
    preview: tuple | None = None  # (small sRGB uint8, scale, full (h, w)) for the QC overlay


def parse_box(spec: str, w: int, h: int) -> tuple[int, int, int, int]:
    v = [float(p) for p in spec.split(",")]
    if len(v) != 4:
        raise SystemExit(f"--card wants x,y,w,h, got {spec!r}")
    if all(0 <= x <= 1 for x in v):  # fractions of the frame
        v = [v[0] * w, v[1] * h, v[2] * w, v[3] * h]
    x, y, bw, bh = (int(round(x)) for x in v)
    return x, y, max(1, bw), max(1, bh)


def measure_neutral(shot: Shot, card: str | None) -> None:
    lin, alpha = shot.lin, shot.alpha
    h, w = lin.shape[:2]
    if card:
        x, y, bw, bh = parse_box(card, w, h)
        patch = lin[y:y + bh, x:x + bw].reshape(-1, 3)
        # trim 10% each side so edges of the card / texture don't count
        lum = luminance(patch)
        lo, hi = np.percentile(lum, [10, 90])
        patch = patch[(lum >= lo) & (lum <= hi)]
        shot.neutral = np.median(patch, axis=0)
        shot.neutral_src = f"card {x},{y},{bw},{bh}"
    else:
        if shot.backdrop_raw is None:
            raise SystemExit(f"{shot.name}: almost no backdrop visible; use --card")
        shot.neutral = shot.backdrop_raw
        shot.neutral_src = "backdrop"
    if shot.neutral.max() > 0.95:  # linear ~ sRGB 250
        shot.warnings.append(
            "neutral is clipped white, so white balance and exposure can't be measured; "
            "shoot the backdrop a stop darker or put a gray card in frame (--card)")
    if np.any(shot.neutral <= 1e-4):
        raise SystemExit(f"{shot.name}: neutral sample is black in a channel; check --card")


def apply_gains(shot: Shot, target_level: float, max_gain: float) -> None:
    gains = target_level / shot.neutral
    if gains.max() > max_gain or gains.min() < 1 / max_gain:
        shot.warnings.append(
            f"correction is large (gains {np.round(gains, 2).tolist()}); "
            "lighting or exposure differs a lot from the rest of the set")
    shot.gains = [round(float(g), 4) for g in gains]
    shot.lin = shot.lin * gains.astype(np.float32)
    if shot.backdrop_raw is not None:
        shot.backdrop = shot.backdrop_raw * gains


# ---------------------------------------------------------------- geometry

def largest_contour(alpha: np.ndarray):
    binary = (alpha > 0.5).astype(np.uint8)
    cnts, _ = cv2.findContours(binary, cv2.RETR_EXTERNAL, cv2.CHAIN_APPROX_NONE)
    if not cnts:
        return None
    return max(cnts, key=cv2.contourArea)


def level_angle(cnt) -> float:
    """Rotation (deg) that squares the subject's min-area rectangle to the frame."""
    (_, _), (rw, rh), ang = cv2.minAreaRect(cnt)
    # bring into (-45, 45]
    while ang > 45:
        ang -= 90
    while ang <= -45:
        ang += 90
    return float(ang)


def rotate(img: np.ndarray, angle: float) -> np.ndarray:
    h, w = img.shape[:2]
    m = cv2.getRotationMatrix2D((w / 2, h / 2), angle, 1.0)
    cos, sin = abs(m[0, 0]), abs(m[0, 1])
    nw, nh = int(h * sin + w * cos), int(h * cos + w * sin)
    m[0, 2] += nw / 2 - w / 2
    m[1, 2] += nh / 2 - h / 2
    return cv2.warpAffine(img, m, (nw, nh), flags=cv2.INTER_CUBIC, borderMode=cv2.BORDER_CONSTANT, borderValue=0)


def order_corners(pts: np.ndarray) -> np.ndarray:
    """tl, tr, br, bl."""
    c = pts.mean(axis=0)
    ang = np.arctan2(pts[:, 1] - c[1], pts[:, 0] - c[0])
    pts = pts[np.argsort(ang)]  # clockwise in image coords, starting near -pi (left)
    tl = np.argmin(pts.sum(axis=1))
    return np.roll(pts, -tl, axis=0)


def _initial_corners(cnt) -> np.ndarray:
    hull = cv2.convexHull(cnt)
    peri = cv2.arcLength(hull, True)
    for eps in np.linspace(0.005, 0.08, 40):
        a = cv2.approxPolyDP(hull, eps * peri, True)
        if len(a) == 4:
            return order_corners(a.reshape(4, 2).astype(np.float64))
    # parts sticking out past the board edge: start from the min-area box
    return order_corners(cv2.boxPoints(cv2.minAreaRect(cnt)).astype(np.float64))


def _ransac_line(t: np.ndarray, off: np.ndarray, tol: float, rng) -> tuple[float, float] | None:
    """Fit off = m*t + c to the largest consistent subset (the board edge),
    ignoring knobs/jacks that stick out over part of the side."""
    n = len(t)
    if n < 8:
        return None
    best = None
    for _ in range(300):
        i, j = rng.choice(n, 2, replace=False)
        if abs(t[j] - t[i]) < 1e-6:
            continue
        m = (off[j] - off[i]) / (t[j] - t[i])
        c = off[i] - m * t[i]
        inl = np.abs(off - (m * t + c)) < tol
        if best is None or inl.sum() > best.sum():
            best = inl
    if best is None or best.sum() < 0.3 * n:
        return None
    m, c = np.polyfit(t[best], off[best], 1)
    return float(m), float(c)


def find_quad(cnt, min_corner: float = 82.0) -> np.ndarray | None:
    """Four corners of a (possibly rounded) rectangular board outline. Each side
    is the dominant straight edge of the outermost outline, so rounded corners
    and parts that overhang part of a side don't move it."""
    corners = _initial_corners(cnt)
    pts = cnt.reshape(-1, 2).astype(np.float64)
    rng = np.random.default_rng(0)
    lines = []
    for i in range(4):
        p, q = corners[i], corners[(i + 1) % 4]
        d = q - p
        L = np.linalg.norm(d)
        if L < 20:
            return None
        u = d / L
        out = np.array([u[1], -u[0]])  # outward normal (corners run clockwise)
        t = (pts - p) @ u
        off = (pts - p) @ out
        sel = (t > 0.12 * L) & (t < 0.88 * L) & (off > -0.25 * L)
        if sel.sum() < 10:
            return None
        # outermost outline point per bin along the side
        bins = np.minimum(((t[sel] - 0.12 * L) / (0.76 * L) * 120).astype(int), 119)
        bt, bo = [], []
        for b in np.unique(bins):
            k = bins == b
            j = np.argmax(off[sel][k])
            bt.append(t[sel][k][j])
            bo.append(off[sel][k][j])
        fit = _ransac_line(np.array(bt), np.array(bo), 0.006 * L + 2, rng)
        if fit is None:
            return None
        m, c = fit
        p0 = p + c * out  # point on the edge line at t=0
        dirv = u + m * out
        lines.append((p0, dirv / np.linalg.norm(dirv)))
    res = []
    for i in range(4):
        (p1, d1), (p2, d2) = lines[i - 1], lines[i]
        A = np.array([d1, -d2]).T
        if abs(np.linalg.det(A)) < 1e-6:
            return None
        s_ = np.linalg.solve(A, p2 - p1)
        res.append(p1 + s_[0] * d1)
    quad = order_corners(np.array(res))
    # a part overhanging most of a short side can win that side's fit and skew
    # the quad; real perspective on a top-down shot keeps corners near 90°
    # (angled video frames pass min_corner=0)
    for i in range(4):
        v1, v2 = quad[i - 1] - quad[i], quad[(i + 1) % 4] - quad[i]
        cosang = abs(v1 @ v2) / (np.linalg.norm(v1) * np.linalg.norm(v2) + 1e-9)
        if math.degrees(math.acos(min(1.0, cosang))) < min_corner:
            return None
    # sanity: the quad should cover most of the outline's area
    if cv2.contourArea(quad.astype(np.float32)) < 0.6 * cv2.contourArea(cnt):
        return None
    return quad


def straighten(shot: Shot, rgb_lin: np.ndarray, alpha: np.ndarray, mode: str,
               aspect: float | None, max_angle: float):
    if mode == "none":
        return rgb_lin, alpha
    cnt = largest_contour(alpha)
    if cnt is None:
        shot.warnings.append("no subject found for geometry; left as shot")
        return rgb_lin, alpha
    stack = np.dstack([rgb_lin, alpha])
    if mode == "flat":
        quad = find_quad(cnt)
        if quad is None:
            shot.warnings.append("flat: couldn't find four straight sides; fell back to level")
            mode = "level"
        else:
            tl, tr, br, bl = quad
            w = (np.linalg.norm(tr - tl) + np.linalg.norm(br - bl)) / 2
            h = (np.linalg.norm(bl - tl) + np.linalg.norm(br - tr)) / 2
            if aspect:  # W/H of the real object; keep the longer side's length
                a = aspect if (w >= h) == (aspect >= 1) else 1 / aspect
                if w >= h:
                    h = w / a
                else:
                    w = h * a
            margin = 0.15 * max(w, h)  # keep things that stick out past the outline
            dst = np.array([[margin, margin], [margin + w, margin], [margin + w, margin + h],
                            [margin, margin + h]], np.float32)
            m = cv2.getPerspectiveTransform(quad.astype(np.float32), dst)
            # warp the whole frame so knobs/jacks beyond the outline survive
            hh, ww = alpha.shape
            corners = cv2.perspectiveTransform(
                np.array([[[0, 0], [ww, 0], [ww, hh], [0, hh]]], np.float32), m)[0]
            x0, y0 = corners.min(axis=0)
            x1, y1 = corners.max(axis=0)
            # clamp the canvas so a wild homography can't explode memory
            cap = 3 * max(ww, hh)
            x0, y0 = max(x0, -cap), max(y0, -cap)
            x1, y1 = min(x1, cap), min(y1, cap)
            t = np.array([[1, 0, -x0], [0, 1, -y0], [0, 0, 1]], np.float64)
            m2 = t @ m
            out = cv2.warpPerspective(stack, m2, (int(x1 - x0), int(y1 - y0)), flags=cv2.INTER_CUBIC,
                                      borderMode=cv2.BORDER_CONSTANT, borderValue=0)
            a_out = out[..., 3]
            shot.quad = quad.round(1).tolist()
            skew = abs(math.degrees(math.atan2(tr[1] - tl[1], tr[0] - tl[0])))
            shot.angle = round(float(skew if skew < 45 else skew - 90), 2)
            return out[..., :3].clip(0, None), a_out.clip(0, 1)
    if mode == "level":
        ang = level_angle(cnt)
        if abs(ang) > max_angle:
            shot.warnings.append(f"level: subject is {ang:.1f}° off; over --max-angle, left as shot")
            return rgb_lin, alpha
        shot.angle = round(ang, 2)
        if abs(ang) < 0.05:
            return rgb_lin, alpha
        out = rotate(stack, ang)
        return out[..., :3].clip(0, None), out[..., 3].clip(0, 1)
    raise SystemExit(f"unknown geometry mode {mode}")


# ---------------------------------------------------------------- cut + compose

def solidify(alpha: np.ndarray) -> np.ndarray:
    """Make the subject's interior fully opaque. Models often leave dark, glossy areas
    (black solder mask) partly transparent, which would let the backdrop through.
    Only a thin band at the outline (and around kept holes) stays soft."""
    solid = (alpha > 0.5).astype(np.uint8)
    k = max(3, int(0.004 * max(alpha.shape))) | 1
    core = cv2.erode(solid, np.ones((k, k), np.uint8))
    a = alpha.copy()
    a[core > 0] = 1.0
    return a


def decontaminate(rgb_lin: np.ndarray, alpha: np.ndarray, backdrop: np.ndarray) -> np.ndarray:
    """Remove backdrop colour bleeding into soft edges: F = (I - (1-a)B) / a.
    Only in a thin band around the outline; elsewhere it would invent colour."""
    a = alpha[..., None]
    solid = (alpha > 0.5).astype(np.uint8)
    k = max(5, int(0.006 * max(alpha.shape))) | 1
    band = cv2.dilate(solid, np.ones((k, k), np.uint8)) - cv2.erode(solid, np.ones((k, k), np.uint8))
    edge = (alpha > 0.02) & (alpha < 0.98) & (band > 0)
    f = rgb_lin.copy()
    fe = (rgb_lin - (1 - a) * backdrop) / np.maximum(a, 0.02)
    f[edge] = np.clip(fe[edge], 0, 1)
    return f


def crop_to_subject(rgba: np.ndarray) -> np.ndarray | None:
    ys, xs = np.nonzero(rgba[..., 3] > 0.02)
    if len(xs) == 0:
        return None
    return rgba[ys.min():ys.max() + 1, xs.min():xs.max() + 1]


def drop_shadow(alpha: np.ndarray, size: tuple[int, int], opacity: float) -> np.ndarray:
    h, w = alpha.shape
    blur = max(3, int(0.03 * max(h, w))) | 1
    sh = cv2.GaussianBlur(alpha, (0, 0), blur / 2)
    dy = int(0.015 * max(h, w))
    sh = np.roll(sh, dy, axis=0)
    sh[:dy] = 0
    return sh * opacity


def compose(cut: np.ndarray, W: int, H: int, scale: float, bg, shadow: float) -> Image.Image:
    h, w = cut.shape[:2]
    nw, nh = max(1, round(w * scale)), max(1, round(h * scale))
    interp = cv2.INTER_AREA if scale < 1 else cv2.INTER_CUBIC
    # resize premultiplied so edges don't pick up dark fringes
    pm = cut.copy()
    pm[..., :3] *= pm[..., 3:4]
    pm = cv2.resize(pm, (nw, nh), interpolation=interp).clip(0, 1)
    a = pm[..., 3]
    canvas_a = np.zeros((H, W), np.float32)
    canvas_pm = np.zeros((H, W, 3), np.float32)
    x0, y0 = (W - nw) // 2, (H - nh) // 2
    # paste, clipping if the subject is larger than the canvas
    sx0, sy0 = max(0, -x0), max(0, -y0)
    dx0, dy0 = max(0, x0), max(0, y0)
    cw, ch = min(nw - sx0, W - dx0), min(nh - sy0, H - dy0)
    canvas_pm[dy0:dy0 + ch, dx0:dx0 + cw] = pm[sy0:sy0 + ch, sx0:sx0 + cw, :3]
    canvas_a[dy0:dy0 + ch, dx0:dx0 + cw] = a[sy0:sy0 + ch, sx0:sx0 + cw]
    if bg is None:
        rgb = np.where(canvas_a[..., None] > 1e-4, canvas_pm / np.maximum(canvas_a[..., None], 1e-4), 0)
        out = np.dstack([rgb, canvas_a])
        return Image.fromarray((out.clip(0, 1) * 255).round().astype(np.uint8), "RGBA")
    bgc = np.array(bg, np.float32) / 255.0
    base = np.ones((H, W, 3), np.float32) * bgc
    if shadow > 0:
        s = drop_shadow(canvas_a, (W, H), shadow)[..., None]
        base = base * (1 - s)
    rgb = canvas_pm + base * (1 - canvas_a[..., None])
    return Image.fromarray((rgb.clip(0, 1) * 255).round().astype(np.uint8), "RGB")


# ---------------------------------------------------------------- QC

def qc_preview(srgb: np.ndarray) -> tuple[np.ndarray, float]:
    h, w = srgb.shape[:2]
    s = min(1.0, 1200 / max(h, w))
    return cv2.resize((srgb * 255).astype(np.uint8), (round(w * s), round(h * s)), interpolation=cv2.INTER_AREA), s


def qc_overlay(shot: Shot, preview: np.ndarray, s: float, full_hw: tuple[int, int], out: Path,
               card: str | None) -> None:
    """Original shot: backdrop tinted magenta, mask outline green, board quad orange,
    gray card box cyan."""
    img = preview
    h, w = full_hw
    a = cv2.resize(shot.alpha, (img.shape[1], img.shape[0]))
    tint = img.copy()
    tint[a < 0.5] = (tint[a < 0.5] * 0.35 + np.array([255, 0, 255]) * 0.65).astype(np.uint8)
    cnt = largest_contour(a)
    if cnt is not None:
        cv2.drawContours(tint, [cnt], -1, (0, 255, 0), 2)
    if shot.quad:
        q = (np.array(shot.quad) * s).astype(np.int32)
        cv2.polylines(tint, [q], True, (255, 160, 0), 2)
    if card:
        x, y, bw, bh = parse_box(card, w, h)
        cv2.rectangle(tint, (int(x * s), int(y * s)), (int((x + bw) * s), int((y + bh) * s)), (0, 200, 255), 2)
    Image.fromarray(tint).save(out, quality=85)


def contact_sheet(paths: list[Path], labels: list[str], out: Path, cell: int = 400) -> None:
    if not paths:
        return
    cols = min(4, len(paths))
    rows = math.ceil(len(paths) / cols)
    sheet = Image.new("RGB", (cols * cell, rows * (cell + 28)), (235, 235, 235))
    d = ImageDraw.Draw(sheet)
    font = ImageFont.load_default()
    for i, (p, lab) in enumerate(zip(paths, labels)):
        im = Image.open(p).convert("RGBA")
        im.thumbnail((cell - 8, cell - 8))
        bg = Image.new("RGBA", im.size, (200, 200, 200, 255))  # shows transparency as gray
        bg.alpha_composite(im)
        x, y = (i % cols) * cell, (i // cols) * (cell + 28)
        sheet.paste(bg.convert("RGB"), (x + (cell - im.width) // 2, y + 4 + (cell - 8 - im.height) // 2))
        d.text((x + 6, y + cell + 6), lab[:60], fill=(20, 20, 20), font=font)
    sheet.save(out, quality=88)


# ---------------------------------------------------------------- main

def parse_formats(spec: str) -> list[tuple[str, int, int]]:
    out = []
    for part in spec.split(","):
        name, _, size = part.partition("=")
        w, _, h = size.lower().partition("x")
        out.append((name.strip(), int(w), int(h)))
    return out


def gather_inputs(items: list[str]) -> list[Path]:
    files: list[Path] = []
    for it in items:
        p = Path(it)
        if p.is_dir():
            files += sorted(q for q in p.iterdir() if q.suffix.lower() in IMAGE_EXTS)
        elif p.exists():
            files.append(p)
        else:
            raise SystemExit(f"no such file: {it}")
    return files


def cmd_process(args) -> int:
    files = gather_inputs(args.inputs)
    if not files:
        raise SystemExit("no input images")
    out = Path(args.out)
    (out / "qc").mkdir(parents=True, exist_ok=True)
    (out / "master").mkdir(exist_ok=True)
    formats = parse_formats(args.formats)
    bg = parse_color(args.bg)
    rotations = {}
    for part in filter(None, (args.rotate or "").split(",")):
        name, _, deg = part.partition("=")
        d = int(deg) % 360
        if d % 90:
            raise SystemExit(f"--rotate takes multiples of 90, got {part!r}")
        rotations[name.strip()] = d
    aspect = None
    if args.aspect:
        a, _, b = args.aspect.partition(":")
        aspect = float(a) / float(b)

    # pass 1: load, cut out, measure the neutral
    shots: list[Shot] = []
    for f in files:
        print(f"[1/3] {f.name}: cutout + neutral", flush=True)
        shot = Shot(path=f, name=f.stem)
        srgb = load_srgb(f)
        turn = rotations.get(f.stem, rotations.get(f.name, 0))
        if turn:  # clockwise quarter turns, for a shot taken the other way round
            srgb = np.ascontiguousarray(np.rot90(srgb, k=-(turn // 90)))
        shot.alpha = subject_mask(srgb, args.model, args.mask_size)
        shot.lin = srgb_to_linear(srgb).astype(np.float32)
        shot.backdrop_raw = sample_backdrop(shot.lin, shot.alpha)
        bd = shot.backdrop_raw if shot.backdrop_raw is not None else np.array([1.0, 1, 1])
        shot.alpha, shot.holes = resolve_holes(shot.alpha, srgb, linear_to_srgb(bd), args.holes)
        shot.alpha = solidify(shot.alpha)
        if args.wb != "none":
            measure_neutral(shot, args.card)
        shot.preview = qc_preview(srgb) + (srgb.shape[:2],)
        if shot.alpha.mean() < 0.01:
            shot.warnings.append("subject mask is tiny; cutout probably failed")
        edge = np.concatenate([shot.alpha[0], shot.alpha[-1], shot.alpha[:, 0], shot.alpha[:, -1]])
        if (edge > 0.5).mean() > 0.01:
            shot.warnings.append("subject touches the frame edge; it may be cut off")
        shots.append(shot)

    # shared neutral target: explicit, from the reference shot, or the set median
    target = None
    if args.wb != "none":
        if args.level is not None:
            target = float(srgb_to_linear(np.array(args.level / 255.0)))
            src = f"--level {args.level}"
        elif args.ref:
            ref = next((s for s in shots if s.path.name == Path(args.ref).name or s.name == args.ref), None)
            if ref is None:
                raise SystemExit(f"--ref {args.ref} is not one of the inputs")
            target = float(luminance(ref.neutral))
            src = f"reference {ref.path.name}"
        else:
            target = float(np.median([luminance(s.neutral) for s in shots]))
            src = "median of the set"
        print(f"neutral target: sRGB {round(float(linear_to_srgb(np.array(target))) * 255)} ({src})")

    # pass 2: colour, geometry, cut
    for shot in shots:
        print(f"[2/3] {shot.name}: colour + geometry", flush=True)
        if target is not None:
            apply_gains(shot, target, args.max_gain)
        if shot.backdrop is None and shot.backdrop_raw is not None:
            shot.backdrop = shot.backdrop_raw  # --wb none: colour as shot
        if args.exposure:
            shot.lin *= 2 ** args.exposure
            if shot.backdrop is not None:
                shot.backdrop = shot.backdrop * 2 ** args.exposure
        backdrop = shot.backdrop
        rgb, alpha = straighten(shot, shot.lin, shot.alpha, args.geometry, aspect, args.max_angle)
        prev, ps, hw = shot.preview
        qc_overlay(shot, prev, ps, hw, out / "qc" / f"{shot.name}.jpg", args.card)
        if backdrop is not None:
            rgb = decontaminate(rgb, alpha, backdrop.astype(np.float32))
        lin_clip = (luminance(rgb)[alpha > 0.5] > 0.98).mean() if (alpha > 0.5).any() else 0
        if lin_clip > 0.02:
            shot.warnings.append(f"{lin_clip:.0%} of the subject is clipped white")
        srgb = linear_to_srgb(rgb).astype(np.float32)
        if args.sharpen > 0:
            blur = cv2.GaussianBlur(srgb, (0, 0), 1.2)
            srgb = (srgb + args.sharpen * (srgb - blur)).clip(0, 1)
        cut = crop_to_subject(np.dstack([srgb, alpha]).astype(np.float32))
        if cut is None:
            shot.warnings.append("empty cutout")
            continue
        shot.cut = cut
        Image.fromarray((cut.clip(0, 1) * 255).round().astype(np.uint8), "RGBA").save(
            out / "master" / f"{shot.name}.png")
        # free the big arrays
        shot.lin = None
        shot.alpha = None
        shot.preview = None

    # pass 3: frame and export
    good = [s for s in shots if s.cut is not None]
    sheet_paths, sheet_labels = [], []
    for name, W, H in formats:
        (out / name).mkdir(exist_ok=True)
        fits = {s.name: min(args.fill * W / s.cut.shape[1], args.fill * H / s.cut.shape[0]) for s in good}
        uniform = min(fits.values()) if args.scale == "uniform" and fits else None
        for s in good:
            print(f"[3/3] {s.name}: {name} {W}x{H}", flush=True)
            im = compose(s.cut, W, H, uniform or fits[s.name], bg, args.shadow)
            ext = "png" if bg is None else "jpg"
            p = out / name / f"{s.name}.{ext}"
            im.save(p, **({"quality": args.quality, "subsampling": 0} if ext == "jpg" else {}))
            if name == formats[0][0]:
                sheet_paths.append(p)
                sheet_labels.append(s.name + ("  [!]" if s.warnings else ""))
    contact_sheet(sheet_paths, sheet_labels, out / "contact-sheet.jpg")

    report = {
        "neutral_target_srgb": None if target is None else round(float(linear_to_srgb(np.array(target))) * 255),
        "settings": {k: v for k, v in vars(args).items() if k not in ("func", "inputs")},
        "shots": [{
            "file": str(s.path), "neutral_from": s.neutral_src,
            "neutral_srgb": None if s.neutral is None else
            [round(float(v) * 255) for v in linear_to_srgb(s.neutral)],
            "gains": s.gains, "holes": s.holes, "angle_deg": s.angle, "quad": s.quad, "warnings": s.warnings,
        } for s in shots],
    }
    (out / "report.json").write_text(json.dumps(report, indent=2))
    n_warn = sum(1 for s in shots if s.warnings)
    print(f"done: {len(good)}/{len(shots)} shots -> {out}  ({n_warn} with warnings, see report.json)")
    for s in shots:
        for w_ in s.warnings:
            print(f"  ! {s.name}: {w_}")
    return 0


# ---------------------------------------------------------------- turntable video

def _board_outline(w: float, h: float, r: float, n: int = 12) -> np.ndarray:
    pts = []
    for cx, cy, a0 in ((w - r, r, -90), (w - r, h - r, 0), (r, h - r, 90), (r, r, 180)):
        for t in np.linspace(a0, a0 + 90, n):
            pts.append((cx + r * math.cos(math.radians(t)), cy + r * math.sin(math.radians(t))))
    return np.array(pts, np.float32)


def _quad_centre(q: np.ndarray) -> np.ndarray:
    """Where the diagonals cross: the board's centre, perspective-correct."""
    p1, p2, p3, p4 = q
    t = np.linalg.solve(np.array([p3 - p1, p2 - p4]).T, p2 - p1)
    return p1 + t[0] * (p3 - p1)


def _gauss1d(x: np.ndarray, sigma: float) -> np.ndarray:
    if sigma <= 0:
        return x
    r = int(3 * sigma) + 1
    k = np.exp(-0.5 * (np.arange(-r, r + 1) / sigma) ** 2)
    k /= k.sum()
    pad = np.pad(x, (r, r), mode="edge")
    return np.convolve(pad, k, mode="valid")


def _colour_anchors(srgb: np.ndarray, alpha: np.ndarray) -> tuple[np.ndarray, np.ndarray] | None:
    """Linear RGB of the board's silkscreen white and its solder mask."""
    lin = srgb_to_linear(srgb)
    m = alpha > 0.9
    hsv = cv2.cvtColor((srgb * 255).astype(np.uint8), cv2.COLOR_RGB2HSV)
    white = m & (hsv[..., 1] < 40) & (hsv[..., 2] > 170)
    dark = m & (hsv[..., 2] < 60)
    if white.sum() < 200 or dark.sum() < 200:
        return None
    return np.median(lin[white], 0), np.median(lin[dark], 0)


class _Board:
    """The board's top face in mm, and where it sits in one frame."""

    def __init__(self, w: float, h: float, radius: float, holes: list[tuple[float, float]], hole_d: float):
        self.w, self.h, self.r, self.holes, self.hole_d = w, h, radius, holes, hole_d

    def oriented(self, swap: bool) -> "_Board":
        if not swap:
            return self
        return _Board(self.h, self.w, self.r, [(y, x) for x, y in self.holes], self.hole_d)

    def homography(self, quad: np.ndarray) -> np.ndarray:
        src = np.float32([[0, 0], [self.w, 0], [self.w, self.h], [0, self.h]])
        return cv2.getPerspectiveTransform(src, quad.astype(np.float32))


def _backdropish(srgb: np.ndarray) -> np.ndarray:
    return (srgb.max(2) > 0.55) & ((srgb.max(2) - srgb.min(2)) < 0.10)


def _halo(srgb: np.ndarray, alpha: np.ndarray) -> np.ndarray:
    """Backdrop-coloured pixels the model kept, reached from outside through other
    backdrop-coloured pixels (the board's dark edge stops the growth)."""
    outside = alpha < 0.5
    grow = outside.copy()
    bd = _backdropish(srgb)
    for _ in range(12):
        grow = (cv2.dilate(grow.astype(np.uint8), np.ones((3, 3), np.uint8)) > 0) & (bd | outside)
    return grow & ~outside


def _refine_quad(srgb: np.ndarray, alpha: np.ndarray, quad: np.ndarray) -> np.ndarray:
    """The board's corners fitted to the mask without the halo under its near edge."""
    a = solidify(alpha)
    cnt = largest_contour(np.where(_halo(srgb, a), 0, a))
    q2 = find_quad(cnt, min_corner=0) if cnt is not None else None
    if q2 is None:
        return quad
    q2 = np.asarray(q2, np.float64)
    return np.roll(q2, -min(range(4), key=lambda s: np.linalg.norm(np.roll(q2, -s, 0) - quad)), 0)


_AA_SHIFT = 4


def _fill_aa(shape: tuple[int, int], polys: list[np.ndarray]) -> np.ndarray:
    """Anti-aliased, sub-pixel polygon fill, 0..1."""
    m = np.zeros(shape, np.uint8)
    pts = [np.round(p * (1 << _AA_SHIFT)).astype(np.int32) for p in polys]
    cv2.fillPoly(m, pts, 255, lineType=cv2.LINE_AA, shift=_AA_SHIFT)
    return m.astype(np.float32) / 255


def _video_alpha(srgb: np.ndarray, alpha: np.ndarray, quad: np.ndarray, board: _Board,
                 drop: np.ndarray, trim_halo: bool) -> tuple[np.ndarray, int]:
    """The frame's mask, drawn from the board's known shape where possible.

    `quad` is the board's top face, smoothed over time, and `drop` the image offset
    of its thickness. The board (top face plus its edge) is drawn from the KiCad
    outline, so its outline is steady from frame to frame instead of following the
    cutout model's per-frame noise. The model only adds parts that stick out past
    the board (headers, sockets at the far edge). Holes are drawn where light passes
    through: the top opening overlapped with the bottom one."""
    hh, ww = alpha.shape
    hm = board.homography(quad)
    top = cv2.perspectiveTransform(_board_outline(board.w, board.h, board.r, 24)[None], hm)[0]
    slab_pts = cv2.convexHull(np.concatenate([top, top + drop]).astype(np.float32)).reshape(-1, 2)
    slab = _fill_aa((hh, ww), [slab_pts])
    # parts overhanging the board: the model's mask outside the slab, minus backdrop
    # and thin slivers (the model's edge noise)
    a = solidify(alpha)
    if trim_halo:
        a = np.where(_halo(srgb, a), 0, a)
    over = ((a > 0.5) & ~_backdropish(srgb) & (slab < 0.5)).astype(np.uint8)
    over = cv2.morphologyEx(over, cv2.MORPH_OPEN, np.ones((7, 7), np.uint8))
    n, lab, st, _ = cv2.connectedComponentsWithStats(over, 8)
    near = cv2.dilate((slab > 0.5).astype(np.uint8), np.ones((5, 5), np.uint8)) > 0
    keep = np.zeros(n, bool)
    for k in range(1, n):  # only blobs attached to the board
        keep[k] = st[k, cv2.CC_STAT_AREA] >= 40 and near[lab == k].any()
    over = keep[lab].astype(np.float32)
    out = np.maximum(slab, cv2.GaussianBlur(over, (0, 0), 0.8) * (a > 0.02))
    # mounting holes
    t = np.linspace(0, 2 * math.pi, 64)
    holes = np.zeros((hh, ww), np.float32)
    for hx, hy in board.holes:
        rr = 0.5 * board.hole_d
        circ = np.stack([hx + rr * np.cos(t), hy + rr * np.sin(t)], 1).astype(np.float32)
        ell = cv2.perspectiveTransform(circ[None], hm)[0]
        holes = np.maximum(holes, _fill_aa((hh, ww), [ell]) * _fill_aa((hh, ww), [ell + drop]))
    nholes = cv2.connectedComponents((holes > 0.5).astype(np.uint8), 8)[0] - 1
    top_face = _fill_aa((hh, ww), [top])
    return np.minimum(out, 1 - holes), nholes, top_face, slab


def _clean_board_edge(lin: np.ndarray, alpha: np.ndarray, top: np.ndarray, slab: np.ndarray) -> np.ndarray:
    """Recolour the board's outline so no backdrop shows in it once it's cut out.

    Pixels along the drawn outline mix in the backdrop, and the strip below the near
    edge (the board's side) mostly shows it. Where such a pixel is lighter than the
    board just inside it, take the board's colour instead (darker on the side face).
    Darker real detail is kept."""
    inner = cv2.erode(((top > 0.99) & (alpha > 0.99)).astype(np.uint8), np.ones((5, 5), np.uint8)).astype(np.float32)
    num = cv2.GaussianBlur(lin * inner[..., None], (0, 0), 3)
    den = cv2.GaussianBlur(inner, (0, 0), 3)[..., None]
    est = num / np.maximum(den, 1e-4)
    band = (slab > 0.01) & (inner < 0.5) & (den[..., 0] > 1e-3)
    side = (slab > 0.01) & (top < 0.5)
    target = np.where(side[..., None], est * 0.6, est)
    use = band & (luminance(lin) > luminance(target) * 1.15 + 0.005)
    out = lin.copy()
    out[use] = target[use]
    return out


_VJOB: dict = {}


def _video_refine(i: int) -> np.ndarray:
    j = _VJOB
    srgb = cv2.cvtColor(cv2.imread(str(j["frames"] / f"{i:05d}.png")), cv2.COLOR_BGR2RGB).astype(np.float32) / 255
    alpha = cv2.imread(str(j["masks"] / f"{i:05d}.png"), 0).astype(np.float32) / 255
    return _refine_quad(srgb, alpha, j["quads"][i])


def _video_frame(i: int) -> int:
    j = _VJOB
    srgb = cv2.cvtColor(cv2.imread(str(j["frames"] / f"{i:05d}.png")), cv2.COLOR_BGR2RGB).astype(np.float32) / 255
    alpha = cv2.imread(str(j["masks"] / f"{i:05d}.png"), 0).astype(np.float32) / 255
    a, nholes, top, slab = _video_alpha(srgb, alpha, j["quads"][i], j["board"], j["drop"], j["trim_halo"])
    lin = srgb_to_linear(srgb).astype(np.float32)
    bd = sample_backdrop(lin, a)
    if bd is not None:
        lin = decontaminate(lin, a, bd.astype(np.float32))
    lin = _clean_board_edge(lin, a, top, slab)
    lin = np.clip(lin * j["gain"] + j["offset"], 0, 1)
    W, H = j["size"]
    m = np.zeros((2, 3))
    m[:, :2] = j["scale"] * j["rot"]
    m[:, 2] = np.array([W / 2, H / 2]) - j["scale"] * j["rot"] @ j["centres"][i]
    pm = np.dstack([linear_to_srgb(lin) * a[..., None], a]).astype(np.float32)
    interp = cv2.INTER_CUBIC if j["scale"] > 1 else cv2.INTER_AREA
    pm = cv2.warpAffine(pm, m, (W, H), flags=interp, borderValue=0).clip(0, 1)
    ca = pm[..., 3:]
    rgb = np.where(ca > 1e-4, pm[..., :3] / np.maximum(ca, 1e-4), 0)
    rgba = (np.dstack([rgb, ca]).clip(0, 1) * 255).round().astype(np.uint8)
    cv2.imwrite(str(j["cut"] / f"{i:05d}.png"), cv2.cvtColor(rgba, cv2.COLOR_RGBA2BGRA))
    return nholes


def _ffmpeg(*args: str) -> None:
    import subprocess
    subprocess.run(["ffmpeg", "-v", "error", "-y", *args], check=True)


def cmd_video(args) -> int:
    import shutil
    import tempfile
    from multiprocessing import Pool

    if shutil.which("ffmpeg") is None:
        raise SystemExit("ffmpeg not found")
    src = Path(args.input)
    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    work = Path(args.work) if args.work else Path(tempfile.mkdtemp(prefix="turntable-"))
    frames, masks, cutd = work / "frames", work / "masks", work / "cut"
    for d in (frames, masks, cutd):
        d.mkdir(parents=True, exist_ok=True)
    warnings: list[str] = []

    # board geometry, mm
    bw, _, bh = args.board.partition("x")
    bw, bh = float(bw), float(bh)
    if args.holes:
        holes = [tuple(float(v) for v in xy.split(",")) for xy in args.holes.split(";") if xy]
    else:
        i_ = args.hole_inset
        holes = [(i_, i_), (bw - i_, i_), (bw - i_, bh - i_), (i_, bh - i_)]
    board = _Board(bw, bh, args.radius, holes, args.hole_d)

    # 1. frames and cutouts (both cached in the work folder)
    fps = args.fps
    if not any(frames.iterdir()):
        print("[1/5] extracting frames", flush=True)
        _ffmpeg("-i", str(src), *(["-vf", f"fps={fps}"] if fps else []), str(frames / "%05d.png"))
        # renumber from 0
        for k, f in enumerate(sorted(frames.glob("*.png"))):
            f.rename(frames / f"{k:05d}.png")
    if not fps:
        import subprocess
        r = subprocess.run(["ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries",
                            "stream=r_frame_rate", "-of", "csv=p=0", str(src)], capture_output=True, text=True)
        num, _, den = r.stdout.strip().partition("/")
        fps = float(num) / float(den or 1)
    files = sorted(frames.glob("*.png"))
    n = len(files)
    quads = []
    prev = None
    for k, f in enumerate(files):
        mp = masks / f.name
        if not mp.exists():
            if k % 25 == 0:
                print(f"[2/5] cutout {k}/{n}", flush=True)
            srgb = cv2.cvtColor(cv2.imread(str(f)), cv2.COLOR_BGR2RGB).astype(np.float32) / 255
            cv2.imwrite(str(mp), (subject_mask(srgb, args.model, args.mask_size) * 255).round().astype(np.uint8))
        alpha = cv2.imread(str(mp), 0).astype(np.float32) / 255
        cnt = largest_contour(alpha)
        q = find_quad(cnt, min_corner=0) if cnt is not None else None
        if q is None:
            if prev is None:
                raise SystemExit(f"no board found in frame {k}")
            q = prev
        q = np.asarray(q, np.float64)
        if prev is not None:  # keep each corner's identity from frame to frame
            q = np.roll(q, -min(range(4), key=lambda s: np.linalg.norm(np.roll(q, -s, 0) - prev)), 0)
        quads.append(q)
        prev = q
    quads = np.array(quads)

    # which image edge is the board's width: over a turn, foreshortening averages out
    e01 = np.linalg.norm(quads[:, 1] - quads[:, 0], axis=1)
    e12 = np.linalg.norm(quads[:, 2] - quads[:, 1], axis=1)
    swap = np.median(np.log(e01 / e12)) > 0 if bw < bh else np.median(np.log(e01 / e12)) < 0
    board = board.oriented(bool(swap))

    # 2. how far it turned, and the camera's roll
    v = quads[:, 1] - quads[:, 0]
    turn = float(np.degrees(np.abs(np.unwrap(np.arctan2(v[:, 1], v[:, 0]))[-1] -
                                   np.arctan2(v[0, 1], v[0, 0]))))
    if args.roll == "auto":
        if turn < 180:
            roll = 0.0
            warnings.append(f"only {turn:.0f} deg of turn: can't measure the camera roll, pass --roll")
        else:
            # every point on a turntable traces an ellipse whose long axis is level
            # when the camera is; fit one per board corner
            tilts = []
            for c in range(4):
                (_, _), (ea, eb), ang = cv2.fitEllipse(quads[:, c].astype(np.float32))
                major = ang if ea >= eb else ang + 90
                tilts.append((major + 90) % 180 - 90)
            roll = float(np.median(tilts))
            if np.ptp(tilts) > 6:
                warnings.append(f"corner ellipses disagree on roll ({np.round(tilts, 1).tolist()})")
    else:
        roll = float(args.roll)
    print(f"[3/5] turn {turn:.0f} deg over {n} frames, camera roll {roll:.1f} deg", flush=True)
    rot = cv2.getRotationMatrix2D((0, 0), roll, 1.0)[:, :2]

    # steady board outline: corners refitted without the halo, then smoothed over time
    _VJOB.update(frames=frames, masks=masks, quads=quads)
    with Pool(args.jobs) as pool:
        refined = np.array(pool.map(_video_refine, range(n)))
    quads = np.stack([np.stack([_gauss1d(refined[:, c, k], args.edge_smooth) for k in range(2)], 1)
                      for c in range(4)], 1)
    jitter = float(np.median(np.linalg.norm(refined - quads, axis=2)))
    print(f"      corner jitter removed: {jitter:.1f} px median", flush=True)
    # the board's thickness, as an image offset: straight down once the roll is out,
    # foreshortened by how steeply the camera looks down (the corner ellipses' ratio)
    (_, _), (ea, eb), _ = cv2.fitEllipse(quads[:, 0].astype(np.float32))
    look = math.sqrt(max(0.0, 1 - (min(ea, eb) / max(ea, eb)) ** 2)) if turn >= 180 else 0.6
    px_mm = np.median([math.sqrt(cv2.contourArea(q.astype(np.float32)) / (board.w * board.h)) for q in quads])
    down = np.linalg.inv(cv2.getRotationMatrix2D((0, 0), roll, 1.0)[:, :2]) @ np.array([0.0, 1.0])
    drop = (args.thickness * px_mm * look * down).astype(np.float32)

    # 3. centre the board every frame (removes shake and off-centre wobble), one scale
    centres = np.array([_quad_centre(q) for q in quads])
    centres = np.stack([_gauss1d(centres[:, k], args.smooth) for k in range(2)], 1)
    W, H = (int(v) for v in args.size.split("x"))
    ext = max(max(np.abs((q - c) @ rot.T)[:, 0].max() / W, np.abs((q - c) @ rot.T)[:, 1].max() / H)
              for q, c in zip(quads, centres))
    scale = args.fill / 2 / ext

    # 4. colour: match a still's silkscreen white and solder mask, one setting for the clip
    gain, offset = np.ones(3, np.float32), np.zeros(3, np.float32)
    if args.ref:
        im = cv2.imread(args.ref, cv2.IMREAD_UNCHANGED)
        if im is None or im.ndim != 3 or im.shape[2] != 4:
            raise SystemExit("--ref must be a transparent master PNG from `process`")
        ref = _colour_anchors(cv2.cvtColor(im[..., :3], cv2.COLOR_BGR2RGB).astype(np.float32) / 255,
                              im[..., 3].astype(np.float32) / 255)
        samples = []
        for k in range(0, n, max(1, n // 20)):
            f = cv2.cvtColor(cv2.imread(str(files[k])), cv2.COLOR_BGR2RGB).astype(np.float32) / 255
            s_ = _colour_anchors(f, cv2.imread(str(masks / files[k].name), 0).astype(np.float32) / 255)
            if s_ is not None:
                samples.append(s_)
        if ref is None or not samples:
            warnings.append("--ref: couldn't find silkscreen white and solder mask; colour left alone")
        else:
            vw = np.median([s_[0] for s_ in samples], 0)
            vd = np.median([s_[1] for s_ in samples], 0)
            gain = ((ref[0] - ref[1]) / np.maximum(vw - vd, 1e-4)).astype(np.float32)
            offset = (ref[1] - gain * vd).astype(np.float32)
            print(f"      colour gain {np.round(gain, 3).tolist()} offset {np.round(offset, 4).tolist()}")
    if args.exposure:
        gain, offset = gain * 2 ** args.exposure, offset * 2 ** args.exposure

    # 5. render cutouts
    print(f"[4/5] rendering {n} frames", flush=True)
    _VJOB.update(frames=frames, masks=masks, cut=cutd, quads=quads.astype(np.float32), board=board,
                 trim_halo=not args.no_trim_halo, drop=drop, gain=gain, offset=offset, size=(W, H), scale=scale,
                 rot=rot, centres=centres)
    with Pool(args.jobs) as pool:
        nholes = pool.map(_video_frame, range(n))
    want = len(board.holes)
    off = sum(1 for h_ in nholes if h_ < want - 1 or h_ > want + 1)
    if off > 0.1 * n:
        warnings.append(f"{off} frames found a hole count far from {want}: check --board/--holes")

    # loop: close the turn so the last frame leads into the first
    seq = list(range(n))
    extra: list[np.ndarray] = []
    if args.loop:
        small = lambda k: cv2.resize(cv2.imread(str(cutd / f"{k:05d}.png"), cv2.IMREAD_UNCHANGED),
                                     (192, 192), interpolation=cv2.INTER_AREA).astype(np.float32)
        f0 = small(0)
        tail = range(max(1, int(0.85 * n)), n)
        diffs = {k: float(np.abs(small(k) - f0).mean()) for k in tail}
        step = float(np.median([np.abs(small(k) - small(k + 1)).mean() for k in range(0, n - 1, max(1, n // 30))]))
        best = min(diffs, key=diffs.get)
        if best < n - 1:
            seq = list(range(best))  # frame `best` is frame 0 again
            print(f"      loop: frames 0-{best - 1}")
        else:
            gap = diffs[best] / max(step, 1e-6)
            nb = int(round(gap)) - 1
            if nb > 6:
                warnings.append(f"the clip stops about {gap:.0f} frames short of a full turn; loop has a visible blend")
                nb = 6
            a_ = cv2.imread(str(cutd / f"{n - 1:05d}.png"), cv2.IMREAD_UNCHANGED).astype(np.float32)
            b_ = cv2.imread(str(cutd / f"{0:05d}.png"), cv2.IMREAD_UNCHANGED).astype(np.float32)
            for e in range(nb):
                t = (e + 1) / (nb + 1)
                extra.append((a_ * (1 - t) + b_ * t).round().astype(np.uint8))
            print(f"      loop: {nb} blended frames close the turn")

    # 6. composite and encode
    print("[5/5] encoding", flush=True)
    bg = parse_color(args.bg) or (255, 255, 255)
    seqdir = work / "seq"
    shutil.rmtree(seqdir, ignore_errors=True)
    (seqdir / "rgba").mkdir(parents=True)
    (seqdir / "flat").mkdir()
    bgc = np.array(bg[::-1], np.float32) / 255  # BGR
    imgs = [(k, None) for k in seq] + [(None, e) for e in extra]
    for idx, (k, e) in enumerate(imgs):
        rgba = cv2.imread(str(cutd / f"{k:05d}.png"), cv2.IMREAD_UNCHANGED) if e is None else e
        cv2.imwrite(str(seqdir / "rgba" / f"{idx:05d}.png"), rgba)
        f = rgba.astype(np.float32) / 255
        a = f[..., 3]
        base = np.ones_like(f[..., :3]) * bgc
        if args.shadow > 0:
            base = base * (1 - drop_shadow(a, (W, H), args.shadow)[..., None])
        flat = f[..., :3] * a[..., None] + base * (1 - a[..., None])
        cv2.imwrite(str(seqdir / "flat" / f"{idx:05d}.png"), (flat * 255).round().astype(np.uint8))
    x264 = ["-c:v", "libx264", "-preset", "slow", "-crf", str(args.crf), "-pix_fmt", "yuv420p",
            "-colorspace", "bt709", "-color_primaries", "bt709", "-color_trc", "bt709", "-movflags", "+faststart"]
    name = args.name or src.stem
    hexbg = "0x%02x%02x%02x" % bg
    written = []
    for fmt, fw, fh in parse_formats(args.formats):
        p_ = out / f"{name}-{fmt}.mp4"
        vf = (f"scale={fw}:{fh}:force_original_aspect_ratio=decrease,"
              f"pad={fw}:{fh}:(ow-iw)/2:(oh-ih)/2:{hexbg}")
        _ffmpeg("-framerate", f"{fps}", "-i", str(seqdir / "flat" / "%05d.png"), "-vf", vf, *x264, str(p_))
        written.append(p_)
    if args.transparent:
        p_ = out / f"{name}-transparent.webm"
        _ffmpeg("-framerate", f"{fps}", "-i", str(seqdir / "rgba" / "%05d.png"), "-c:v", "libvpx-vp9",
                "-pix_fmt", "yuva420p", "-b:v", "0", "-crf", "15", "-row-mt", "1", "-auto-alt-ref", "0", str(p_))
        written.append(p_)
        # QuickTime, Final Cut and Keynote don't read WebM: ProRes 4444 keeps the alpha there
        p_ = out / f"{name}-transparent.mov"
        _ffmpeg("-framerate", f"{fps}", "-i", str(seqdir / "rgba" / "%05d.png"), "-c:v", "prores_ks",
                "-profile:v", "4444", "-pix_fmt", "yuva444p10le", "-alpha_bits", "16", "-vendor", "apl0", str(p_))
        written.append(p_)
    if args.before_after:
        p_ = out / f"{name}-before-after.mp4"
        half = 540
        _ffmpeg("-i", str(src), "-framerate", f"{fps}", "-i", str(seqdir / "flat" / "%05d.png"), "-filter_complex",
                f"[0:v]scale={half}:-2,crop={half}:{half},setsar=1[a];"
                f"[1:v]scale={half}:{half}:force_original_aspect_ratio=decrease,pad={half}:{half}:(ow-iw)/2:(oh-ih)/2:{hexbg},setsar=1[b];"
                "[a][b]hstack", "-shortest", *x264, str(p_))
        written.append(p_)
    report = {"input": str(src), "frames": n, "fps": fps, "turn_deg": round(turn, 1), "roll_deg": round(roll, 2),
              "board_swapped": bool(swap), "corner_jitter_px": round(jitter, 2),
              "edge_drop_px": np.round(drop, 2).tolist(), "scale": round(float(scale), 4),
              "colour_gain": np.round(gain, 4).tolist(), "colour_offset": np.round(offset, 5).tolist(),
              "holes_per_frame": np.bincount(nholes).tolist(), "loop_frames": len(imgs),
              "settings": {k: v for k, v in vars(args).items() if k not in ("func",)},
              "warnings": warnings, "outputs": [str(p_) for p_ in written]}
    (out / f"{name}-report.json").write_text(json.dumps(report, indent=2))
    if not args.work:
        shutil.rmtree(work, ignore_errors=True)
    print(f"done -> {out}")
    for w_ in warnings:
        print(f"  ! {w_}")
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("process", help="process a set of shots")
    p.add_argument("inputs", nargs="+", help="image files or folders")
    p.add_argument("-o", "--out", required=True, help="output folder")
    p.add_argument("--model", default="isnet-general-use",
                   help="rembg model: isnet-general-use (default), birefnet-general (best edges, slow), u2net")
    p.add_argument("--holes", choices=["auto", "fill", "keep"], default="auto",
                   help="auto: cut out round backdrop-coloured holes (mounting holes), fill other gaps "
                        "the model leaves (default); fill: close every gap; keep: trust the model")
    p.add_argument("--mask-size", type=int, default=2048, help="longest side fed to the cutout model")
    g = p.add_argument_group("colour")
    g.add_argument("--wb", choices=["neutral", "none"], default="neutral",
                   help="neutralise each shot to a shared level (default) or leave colour alone")
    g.add_argument("--card", help="gray card box x,y,w,h in pixels or 0..1 fractions; same box for every shot")
    g.add_argument("--ref", help="input file whose neutral level the set should match")
    g.add_argument("--level", type=float, help="force the neutral to this sRGB value (0-255)")
    g.add_argument("--exposure", type=float, default=0.0, help="extra exposure in stops after matching")
    g.add_argument("--max-gain", type=float, default=2.5, help="warn when a channel needs more than this")
    g = p.add_argument_group("geometry")
    g.add_argument("--geometry", choices=["level", "flat", "none"], default="level",
                   help="level: rotate square; flat: also undo perspective (top-down shots of flat boards)")
    g.add_argument("--aspect", help="true W:H of the board for --geometry flat, e.g. 20:100")
    g.add_argument("--rotate", help="turn shots clockwise first, e.g. IMG_0431=90,IMG_0428=180")
    g.add_argument("--max-angle", type=float, default=20, help="don't level a shot tilted more than this")
    g = p.add_argument_group("output")
    g.add_argument("--formats", default=DEFAULT_FORMATS, help=f"name=WxH,... (default {DEFAULT_FORMATS})")
    g.add_argument("--fill", type=float, default=0.8, help="subject size as a fraction of the frame")
    g.add_argument("--scale", choices=["fit", "uniform"], default="fit",
                   help="fit: each subject fills the frame; uniform: one pixel scale for the whole set")
    g.add_argument("--bg", default="white", help="white, transparent or #rrggbb")
    g.add_argument("--shadow", type=float, default=0.0, help="soft drop shadow opacity, e.g. 0.25")
    g.add_argument("--sharpen", type=float, default=0.0, help="unsharp amount, e.g. 0.3")
    g.add_argument("--quality", type=int, default=92, help="JPEG quality")
    p.set_defaults(func=cmd_process)
    v = sub.add_parser("video", help="clean up a turntable video of one board",
                       description="Cut a board out of a turntable clip, level and centre it every frame, "
                                   "match a still's colour, and export loops for social and shop pages.")
    v.add_argument("input", help="video file (one turn of the turntable)")
    v.add_argument("-o", "--out", required=True, help="output folder")
    v.add_argument("--name", help="output file prefix (default: the input's name)")
    v.add_argument("--work", help="keep frames and masks here (re-runs skip the cutout)")
    v.add_argument("--model", default="u2net", help="rembg model (u2net is fast enough for every frame)")
    v.add_argument("--mask-size", type=int, default=1080, help="longest side fed to the cutout model")
    v.add_argument("--fps", type=float, help="resample the clip to this frame rate (default: keep it)")
    v.add_argument("--jobs", type=int, default=4, help="frames rendered in parallel")
    g = v.add_argument_group("board (from its KiCad Edge.Cuts and mounting holes)")
    g.add_argument("--board", required=True, help="outline WxH in mm, e.g. 90x112")
    g.add_argument("--radius", type=float, default=0.0, help="corner radius, mm")
    g.add_argument("--hole-inset", type=float, default=4.0, help="corner mounting holes this far in from each edge, mm")
    g.add_argument("--hole-d", type=float, default=3.2, help="mounting hole diameter, mm")
    g.add_argument("--holes", help="explicit hole centres 'x,y;x,y' in mm from the outline's corner (overrides --hole-inset)")
    g.add_argument("--thickness", type=float, default=1.6, help="board thickness, mm")
    g.add_argument("--edge-smooth", type=float, default=3.0, help="corner smoothing over time, frames (sigma)")
    g.add_argument("--no-trim-halo", action="store_true",
                   help="don't trim backdrop the model kept outside the board (use if white parts overhang the edge)")
    g = v.add_argument_group("look")
    g.add_argument("--ref", help="master PNG from `process` whose colour the clip should match")
    g.add_argument("--exposure", type=float, default=0.0, help="extra exposure in stops")
    g.add_argument("--roll", default="auto", help="camera roll to remove, degrees, or auto (needs most of a turn)")
    g.add_argument("--smooth", type=float, default=2.0, help="centre smoothing, frames (sigma)")
    g.add_argument("--size", default="1080x1080", help="render size WxH (the square the board turns in)")
    g.add_argument("--fill", type=float, default=0.82, help="board's widest extent over the turn, fraction of the frame")
    g.add_argument("--bg", default="white", help="white or #rrggbb")
    g.add_argument("--shadow", type=float, default=0.22, help="soft drop shadow opacity")
    g = v.add_argument_group("output")
    g.add_argument("--formats", default="square=1080x1080,portrait=1080x1350,story=1080x1920",
                   help="name=WxH,... padded with the background")
    g.add_argument("--no-loop", dest="loop", action="store_false", help="don't close the turn into a loop")
    g.add_argument("--transparent", action="store_true",
                   help="also write transparent WebM and ProRes 4444 (the board's edge wobbles: rough)")
    g.add_argument("--no-before-after", dest="before_after", action="store_false", help="skip the comparison clip")
    g.add_argument("--crf", type=int, default=17, help="H.264 quality (lower is better)")
    v.set_defaults(func=cmd_video)
    args = ap.parse_args(argv)
    return args.func(args)


if __name__ == "__main__":
    sys.exit(main())

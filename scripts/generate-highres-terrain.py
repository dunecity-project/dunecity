#!/usr/bin/env python3
"""
Procedural True-HD High Res (144x144 native oversampled) terrain, crater, track,
rubble, and soft shroud/fog generator for DuneCity.

Generates crisp, bright sunlit, geological/photographic-detail Arrakis ground
art (zero smooth pastel/clay softness) at 144 px/tile (9x Classic 16px linear,
81x pixel count).

Run via:
  uv run --no-project --with numpy --with pillow python3 scripts/generate-highres-terrain.py
"""

from __future__ import annotations

import argparse
import math
from pathlib import Path
from typing import Dict, Tuple

import numpy as np
from PIL import Image

TILE = 144
MACRO_TILES = 4
MACRO = TILE * MACRO_TILES
COLS = 11
ROWS = 8

# Normalized top-left Arrakis sun light direction (NW elevated ~38 deg)
LIGHT_DIR = np.array([-0.62, -0.62, 0.48], dtype=np.float32)
LIGHT_DIR /= np.linalg.norm(LIGHT_DIR)

REPO_ROOT = Path(__file__).resolve().parent.parent
OUT_DIR = REPO_ROOT / "imported_sprites" / "highres"
PREVIEW_DIR = Path("/private/tmp/dunecity-work/highres-polish2")


# ---------------------------------------------------------------------------
# Periodic seamless noise, sharp grit & fast O(1) 3x3 Voronoi helpers
# ---------------------------------------------------------------------------

def _fade(t: np.ndarray) -> np.ndarray:
    return t * t * t * (t * (t * 6.0 - 15.0) + 10.0)


def periodic_value_noise(
    u: np.ndarray,
    v: np.ndarray,
    freq_x: int,
    freq_y: int,
    seed: int,
    smooth: bool = True,
) -> np.ndarray:
    """100% tile-periodic value noise in [0, 1] over u, v in [0, 1)."""
    rng = np.random.default_rng(seed)
    grid = rng.random((freq_y, freq_x), dtype=np.float32)

    gx = (u % 1.0) * freq_x
    gy = (v % 1.0) * freq_y

    x0 = np.floor(gx).astype(np.int32) % freq_x
    y0 = np.floor(gy).astype(np.int32) % freq_y
    x1 = (x0 + 1) % freq_x
    y1 = (y0 + 1) % freq_y

    fx = gx - np.floor(gx)
    fy = gy - np.floor(gy)
    if smooth:
        fx = _fade(fx)
        fy = _fade(fy)

    c00 = grid[y0, x0]
    c10 = grid[y0, x1]
    c01 = grid[y1, x0]
    c11 = grid[y1, x1]

    c0 = c00 * (1.0 - fx) + c10 * fx
    c1 = c01 * (1.0 - fx) + c11 * fx
    return (c0 * (1.0 - fy) + c1 * fy).astype(np.float32)


def periodic_crisp_grain(
    u: np.ndarray,
    v: np.ndarray,
    freq: int,
    seed: int,
) -> np.ndarray:
    """Crisp nearest-pixel tile-periodic grain in [0, 1] for razor-sharp 1-2px mineral grit."""
    rng = np.random.default_rng(seed)
    grid = rng.random((freq, freq), dtype=np.float32)
    ix = np.floor((u % 1.0) * freq).astype(np.int32) % freq
    iy = np.floor((v % 1.0) * freq).astype(np.int32) % freq
    return grid[iy, ix]


def periodic_fbm(
    u: np.ndarray,
    v: np.ndarray,
    octaves: Tuple[Tuple[int, float], ...],
    seed: int,
    smooth: bool = True,
) -> np.ndarray:
    """Tile-periodic multi-octave fBm normalized to [0, 1]."""
    acc = np.zeros_like(u, dtype=np.float32)
    total_w = 0.0
    for idx, (freq, weight) in enumerate(octaves):
        acc += weight * periodic_value_noise(u, v, freq, freq, seed + idx * 1013, smooth=smooth)
        total_w += weight
    return acc / max(total_w, 1e-6)


def periodic_ridged(
    u: np.ndarray,
    v: np.ndarray,
    octaves: Tuple[Tuple[int, float], ...],
    seed: int,
    power: float = 2.0,
) -> np.ndarray:
    """Tile-periodic ridged multifractal noise in [0, 1] for sharp craggy ridges."""
    acc = np.zeros_like(u, dtype=np.float32)
    total_w = 0.0
    for idx, (freq, weight) in enumerate(octaves):
        n = periodic_value_noise(u, v, freq, freq, seed + idx * 1619)
        r = 1.0 - np.abs(2.0 * n - 1.0)
        acc += weight * np.power(np.clip(r, 0.0, 1.0), power)
        total_w += weight
    return acc / max(total_w, 1e-6)


def periodic_voronoi_grid(
    u: np.ndarray,
    v: np.ndarray,
    side: int,
    seed: int,
    jitter: float = 0.86,
) -> Tuple[np.ndarray, np.ndarray, np.ndarray, np.ndarray, np.ndarray]:
    """
    Fast O(1) 3x3-neighborhood 100% tile-periodic Voronoi on [0, 1)^2 with side*side cells.
    Returns:
      - f1: distance in cell units (multiply by 1/side for UV units)
      - edge: (f2 - f1) in cell units (sharp border distance)
      - cell_val: deterministic value in [0, 1] per cell
      - vec_x, vec_y: signed vector from nearest feature point to pixel (in cell units)
    """
    rng = np.random.default_rng(seed)
    off_x = 0.5 + (rng.random((side, side), dtype=np.float32) - 0.5) * jitter
    off_y = 0.5 + (rng.random((side, side), dtype=np.float32) - 0.5) * jitter
    vals = rng.random((side, side), dtype=np.float32)

    gx = (u % 1.0) * side
    gy = (v % 1.0) * side
    ix = np.floor(gx).astype(np.int32)
    iy = np.floor(gy).astype(np.int32)
    fx = gx - ix
    fy = gy - iy

    d1 = np.full_like(u, 1e9, dtype=np.float32)
    d2 = np.full_like(u, 1e9, dtype=np.float32)
    val1 = np.zeros_like(u, dtype=np.float32)
    vx1 = np.zeros_like(u, dtype=np.float32)
    vy1 = np.zeros_like(u, dtype=np.float32)

    for dy in (-1, 0, 1):
        ny = (iy + dy) % side
        for dx in (-1, 0, 1):
            nx = (ix + dx) % side
            px = dx + off_x[ny, nx]
            py = dy + off_y[ny, nx]
            rx = fx - px
            ry = fy - py
            dist2 = rx * rx + ry * ry

            closer1 = dist2 < d1
            closer2 = (~closer1) & (dist2 < d2)

            d2 = np.where(closer1, d1, np.where(closer2, dist2, d2))
            d1 = np.where(closer1, dist2, d1)
            val1 = np.where(closer1, vals[ny, nx], val1)
            vx1 = np.where(closer1, rx, vx1)
            vy1 = np.where(closer1, ry, vy1)

    f1 = np.sqrt(np.maximum(d1, 0.0)).astype(np.float32)
    f2 = np.sqrt(np.maximum(d2, 0.0)).astype(np.float32)
    return f1, (f2 - f1).astype(np.float32), val1, vx1, vy1


def smoothstep(edge0: float, edge1: float, x: np.ndarray) -> np.ndarray:
    t = np.clip((x - edge0) / (edge1 - edge0 + 1e-8), 0.0, 1.0)
    return t * t * (3.0 - 2.0 * t)


def make_padded_uv(size: int = TILE, pad: int = 1) -> Tuple[np.ndarray, np.ndarray]:
    """Returns padded (u, v) grid of shape (size+2*pad, size+2*pad) so border gradients are exact."""
    coords = (np.arange(-pad, size + pad, dtype=np.float32) + 0.5) / float(size)
    u, v = np.meshgrid(coords, coords)
    return u, v


def shade_heightfield(
    height_padded: np.ndarray,
    strength: float = 12.0,
    pad: int = 1,
) -> Tuple[np.ndarray, np.ndarray, np.ndarray]:
    """
    Compute physically calibrated central-difference normal dot light, slope magnitude,
    and interior height. `strength` is scaled automatically to UV units (calibrated
    against 48px reference so 144px gradients remain crisp and strong).
    """
    scale = 0.5 * strength * (float(TILE) / 48.0)
    dh_dx = (height_padded[pad:-pad, pad + 1 : height_padded.shape[1] - pad + 1]
             - height_padded[pad:-pad, pad - 1 : height_padded.shape[1] - pad - 1]) * scale
    dh_dy = (height_padded[pad + 1 : height_padded.shape[0] - pad + 1, pad:-pad]
             - height_padded[pad - 1 : height_padded.shape[0] - pad - 1, pad:-pad]) * scale

    nx = -dh_dx
    ny = -dh_dy
    nz = np.ones_like(nx, dtype=np.float32)
    inv_len = 1.0 / np.sqrt(nx * nx + ny * ny + nz * nz)
    nx *= inv_len
    ny *= inv_len
    nz *= inv_len

    ndotl = nx * LIGHT_DIR[0] + ny * LIGHT_DIR[1] + nz * LIGHT_DIR[2]
    slope = np.sqrt(dh_dx * dh_dx + dh_dy * dh_dy)
    return ndotl.astype(np.float32), slope.astype(np.float32), height_padded[pad:-pad, pad:-pad]


def autotile_sdf(
    u: np.ndarray,
    v: np.ndarray,
    mask: int,
    inset: float = 0.13,
    corner_p: float = 1.65,
    p_cap: float = 1.85,
    p_island: float = 1.90,
    cap_start: float = 0.50,
) -> np.ndarray:
    """
    Mathematically seamless signed distance field for 4-bit autotiles with
    smooth organic diagonal corner beveling (Classic Dune II style).
    mask bits: 1=UP, 2=RIGHT, 4=DOWN, 8=LEFT.
    Positive inside the feature, negative outside (background).
    """
    up = bool(mask & 1)
    right = bool(mask & 2)
    down = bool(mask & 4)
    left = bool(mask & 8)

    n_conn = int(up) + int(right) + int(down) + int(left)

    if n_conn == 4:
        return np.full_like(u, 1.0, dtype=np.float32)

    if n_conn == 0:
        r_half = 0.5 - inset
        dx = np.abs(u - 0.5)
        dy = np.abs(v - 0.5)
        dist = (np.power(dx, p_island) + np.power(dy, p_island)) ** (1.0 / p_island)
        return (r_half - dist).astype(np.float32)

    if n_conn == 3:
        if not up:
            return (v - inset).astype(np.float32)
        if not down:
            return ((1.0 - v) - inset).astype(np.float32)
        if not left:
            return (u - inset).astype(np.float32)
        return ((1.0 - u) - inset).astype(np.float32)

    if n_conn == 2:
        if up and down:
            return (np.minimum(u, 1.0 - u) - inset).astype(np.float32)
        if left and right:
            return (np.minimum(v, 1.0 - v) - inset).astype(np.float32)

        cx = 1.0 if right else 0.0
        cy = 1.0 if down else 0.0
        R = 1.0 - inset
        dx = np.abs(u - cx)
        dy = np.abs(v - cy)
        dist = (np.power(dx, corner_p) + np.power(dy, corner_p)) ** (1.0 / corner_p)
        return (R - dist).astype(np.float32)

    # n_conn == 1 (1-tile peninsula / promontory): C1-continuous with connected edge
    rx = 0.5 - inset
    ry = max(1e-4, (1.0 - inset) - cap_start)
    if up:
        dx = np.abs(u - 0.5) / rx
        dy = np.maximum(0.0, v - cap_start) / ry
    elif down:
        dx = np.abs(u - 0.5) / rx
        dy = np.maximum(0.0, (1.0 - cap_start) - v) / ry
    elif left:
        dx = np.maximum(0.0, u - cap_start) / ry
        dy = np.abs(v - 0.5) / rx
    else:
        dx = np.maximum(0.0, (1.0 - cap_start) - u) / ry
        dy = np.abs(v - 0.5) / rx

    dist = (np.power(dx, p_cap) + np.power(dy, p_cap)) ** (1.0 / p_cap)
    return (rx * (1.0 - dist)).astype(np.float32)


def exposed_edge_distance(u: np.ndarray, v: np.ndarray, mask: int) -> np.ndarray:
    """Minimum distance to any exposed (unconnected) tile border in [0, 1]."""
    d = np.full_like(u, 1.0, dtype=np.float32)
    if not (mask & 1):
        d = np.minimum(d, v)
    if not (mask & 4):
        d = np.minimum(d, 1.0 - v)
    if not (mask & 8):
        d = np.minimum(d, u)
    if not (mask & 2):
        d = np.minimum(d, 1.0 - u)
    return d.astype(np.float32)


def exposed_border_fade(
    u: np.ndarray,
    v: np.ndarray,
    mask: int,
    zero_margin: float,
    full_margin: float,
) -> np.ndarray:
    """Smooth mask that is strictly 0.0 within zero_margin of any exposed tile border."""
    fade = np.ones_like(u, dtype=np.float32)
    if not (mask & 1):
        fade *= smoothstep(zero_margin, full_margin, v)
    if not (mask & 4):
        fade *= smoothstep(zero_margin, full_margin, 1.0 - v)
    if not (mask & 8):
        fade *= smoothstep(zero_margin, full_margin, u)
    if not (mask & 2):
        fade *= smoothstep(zero_margin, full_margin, 1.0 - u)
    return fade.astype(np.float32)


def to_uint8_rgb(rgb: np.ndarray) -> np.ndarray:
    return np.clip(np.rint(rgb), 0, 255).astype(np.uint8)


def to_uint8_rgba(rgb: np.ndarray, alpha: np.ndarray | None = None) -> np.ndarray:
    out = np.empty((rgb.shape[0], rgb.shape[1], 4), dtype=np.uint8)
    if alpha is None:
        out[..., :3] = np.clip(np.rint(rgb), 0, 255).astype(np.uint8)
        out[..., 3] = 255
    else:
        a_u8 = np.clip(np.rint(alpha), 0, 255).astype(np.uint8)
        out[..., 3] = a_u8
        # Zero RGB where fully transparent for cleaner PNG compression
        visible = a_u8 > 0
        out[..., :3] = np.where(visible[..., None], np.clip(np.rint(rgb), 0, 255).astype(np.uint8), 0)
    return out


def save_png(img: Image.Image, path: Path) -> None:
    img.save(path, format="PNG", optimize=True, compress_level=9)


# ---------------------------------------------------------------------------
# Base Seamless 144x144 Terrain Surfaces (crisp photographic desert detail!)
# ---------------------------------------------------------------------------

def build_sand_base() -> Tuple[np.ndarray, np.ndarray]:
    """
    Bright sunlit Arrakis golden sand (mean ~RGB(218, 178, 118)) with crisp
    high-resolution desert texture: sharpened wind-carved sand micro-ripples,
    fine tactile quartz & ochre sand grains at 1-2px scale, and sparse tiny
    3D-shaded desert pebbles. 100% tile-periodic with restrained macro contrast
    so open desert shows zero grid repetition.
    """
    u, v = make_padded_uv(TILE, pad=1)
    u_i = u[1:-1, 1:-1]
    v_i = v[1:-1, 1:-1]

    # Gentle macro sand undulation (very low contrast so wide deserts never show grid repeat!)
    broad = periodic_fbm(u, v, ((2, 0.55), (4, 0.45)), seed=101)

    # Organic wind-carved sand micro-ripples (broken up naturally by strong warp + patch envelope
    # so wide deserts read as natural Sahara sand, NEVER uniform diagonal corduroy!)
    warp_a = periodic_fbm(u, v, ((2, 0.50), (4, 0.32), (8, 0.18)), seed=107)
    warp_b = periodic_fbm(u, v, ((2, 0.50), (4, 0.30), (8, 0.20)), seed=111)
    ripple_env = smoothstep(0.24, 0.82, periodic_fbm(u, v, ((2, 0.50), (4, 0.30), (8, 0.20)), seed=115))

    phase1 = 2.0 * math.pi * (4.0 * u + 2.0 * v + (warp_a - 0.5) * 1.65)
    phase2 = 2.0 * math.pi * (2.0 * u + 4.0 * v - (warp_b - 0.5) * 1.45 + 0.37)
    w1 = 0.5 + 0.38 * np.sin(phase1) + 0.12 * np.sin(2.0 * phase1 - 0.5)
    w2 = 0.5 + 0.38 * np.sin(phase2) + 0.12 * np.sin(2.0 * phase2 - 0.4)
    ripples = (0.58 * w1 + 0.42 * w2) * (0.20 + 0.80 * ripple_env)

    # Crisp micro-grain heightfield (24, 48, 96 linear/crisp) for true tactile sand grit
    med_grit = periodic_fbm(u, v, ((16, 0.40), (32, 0.35), (64, 0.25)), seed=121, smooth=False)
    fine_grit = periodic_value_noise(u, v, 96, 96, seed=127, smooth=False)
    px_grain = periodic_crisp_grain(u_i, v_i, TILE, seed=131)
    px_grain2 = periodic_crisp_grain(u_i, v_i, TILE // 2, seed=137)

    # Subtle macro wind-ripples + crisp fine granular sand normal relief
    h_macro = 0.38 * broad + 0.40 * ripples + 0.22 * med_grit
    ndotl_m, _, h = shade_heightfield(h_macro, strength=2.25, pad=1)

    h_micro = 0.48 * med_grit + 0.52 * fine_grit
    ndotl_g, _, _ = shade_heightfield(h_micro, strength=1.55, pad=1)

    # Bright warm sunlit Arrakis gold palette (mean ~RGB(218, 180, 120))
    base_rgb = np.array([220.0, 181.0, 121.0], dtype=np.float32)
    shadow_rgb = np.array([192.0, 151.0, 91.0], dtype=np.float32)
    lit_rgb = np.array([242.0, 208.0, 148.0], dtype=np.float32)

    shade_m = np.clip((ndotl_m - LIGHT_DIR[2]) * 1.65, -1.0, 1.0)
    rgb = np.where(
        shade_m[..., None] >= 0.0,
        base_rgb + (lit_rgb - base_rgb) * shade_m[..., None],
        base_rgb + (base_rgb - shadow_rgb) * shade_m[..., None],
    )

    # Crisp tactile micro-normal sand-grain relief (kills flat pastel smoothness!)
    shade_g = np.clip((ndotl_g - LIGHT_DIR[2]) * 2.15, -1.0, 1.0)
    rgb += shade_g[..., None] * np.array([16.5, 14.0, 10.5], dtype=np.float32)

    # Crisp 1-2px mineral quartz & warm ochre sand grains
    b_int = broad[1:-1, 1:-1]
    m_int = med_grit[1:-1, 1:-1]
    rgb[..., 0] += (b_int - 0.5) * 5.5 + (m_int - 0.5) * 11.0 + (px_grain2 - 0.5) * 9.5 + (px_grain - 0.5) * 13.5
    rgb[..., 1] += (b_int - 0.5) * 4.5 + (m_int - 0.5) * 9.5 + (px_grain2 - 0.5) * 8.0 + (px_grain - 0.5) * 11.5
    rgb[..., 2] += (b_int - 0.5) * 3.5 + (m_int - 0.5) * 7.5 + (px_grain2 - 0.5) * 6.5 + (px_grain - 0.5) * 8.5

    # Sparkling sunlit quartz micro-glints + tiny warm dark iron-oxide sand flecks
    glint = np.clip((px_grain - 0.92) / 0.08, 0.0, 1.0) * 24.0
    dark_speck = np.clip((0.065 - px_grain) / 0.065, 0.0, 1.0) * 16.0
    rgb += glint[..., None] * np.array([1.0, 0.96, 0.84], dtype=np.float32)
    rgb -= dark_speck[..., None] * np.array([1.0, 0.88, 0.70], dtype=np.float32)

    # Sparse tiny 3D-shaded desert grit / micro-pebbles (subtle, ~9% of Voronoi cells)
    f1, _, cval, vx, vy = periodic_voronoi_grid(u_i, v_i, side=22, seed=149, jitter=0.88)
    peb_rad = 0.16 + 0.10 * ((cval * 13.7) % 1.0)
    peb_keep = (cval > 0.905).astype(np.float32)
    peb_core = (1.0 - smoothstep(peb_rad * 0.55, peb_rad * 1.05, f1)) * peb_keep
    # Pebble shadow offset slightly SE
    peb_dir = (vx * LIGHT_DIR[0] + vy * LIGHT_DIR[1]) / np.maximum(peb_rad, 1e-4)
    peb_col = np.where(
        peb_dir[..., None] >= 0.0,
        np.array([232.0, 198.0, 142.0], dtype=np.float32),
        np.array([146.0, 112.0, 68.0], dtype=np.float32),
    )
    # Tiny SE contact shadow right beside each pebble
    peb_shd = smoothstep(peb_rad * 1.55, peb_rad * 0.85, f1) * np.clip(-peb_dir, 0.0, 1.0) * peb_keep * (1.0 - peb_core)
    rgb *= (1.0 - peb_shd[..., None] * 0.24)
    rgb = rgb * (1.0 - peb_core[..., None] * 0.72) + peb_col * (peb_core[..., None] * 0.72)

    return np.clip(rgb, 0.0, 255.0).astype(np.float32), h


def build_rock_base() -> Tuple[np.ndarray, np.ndarray]:
    """
    Smooth, natural, sunlit Arrakis weathered sandstone bedrock (mean ~RGB(146, 124, 97)).
    Cleaner geological strata and subtle fractured rock plates with sparse embedded scree
    and crisp 1-2px mineral grit — calibrated to match terrain_rock_macro.png invisibly!
    """
    u, v = make_padded_uv(TILE, pad=1)
    u_i = u[1:-1, 1:-1]
    v_i = v[1:-1, 1:-1]

    # Restrained macro swell & smooth sedimentary meso undulation
    broad = periodic_fbm(u, v, ((2, 0.55), (4, 0.45)), seed=203)
    meso = periodic_fbm(u, v, ((6, 0.45), (12, 0.35), (24, 0.20)), seed=217, smooth=True)
    warp_u = u + (periodic_fbm(u, v, ((2, 0.55), (4, 0.45)), seed=223) - 0.5) * 0.20
    warp_v = v + (periodic_fbm(u, v, ((2, 0.55), (4, 0.45)), seed=229) - 0.5) * 0.20

    # Subtle weathered sedimentary sandstone strata & gentle ridges
    strata_raw = 0.5 + 0.5 * np.sin(2.0 * math.pi * (1.0 * warp_u - 1.0 * warp_v))
    strata_ledge = smoothstep(0.22, 0.78, strata_raw)
    shale_ridge = periodic_ridged(warp_u, warp_v, ((4, 0.50), (8, 0.32), (16, 0.18)), seed=233, power=1.55)

    # Sparse organic hairline bedrock joints (side=5, side=10 — clean, never busy honeycomb)
    _, edge1, cell1, _, _ = periodic_voronoi_grid(u, v, side=5, seed=201, jitter=0.88)
    _, edge2, cell2, _, _ = periodic_voronoi_grid(u, v, side=10, seed=211, jitter=0.88)

    crack_gate = smoothstep(0.38, 0.78, periodic_fbm(u, v, ((2, 0.55), (4, 0.45)), seed=239))
    crack_major = (1.0 - smoothstep(0.0, 0.068, edge1)) * (0.35 + 0.65 * crack_gate)
    crack_minor = (1.0 - smoothstep(0.0, 0.055, edge2)) * (0.25 + 0.75 * crack_gate) * 0.45
    cracks = np.clip(crack_major + crack_minor, 0.0, 1.0)

    # Fine sandstone mineral relief
    fine_rock = periodic_fbm(u, v, ((32, 0.45), (64, 0.35), (128, 0.20)), seed=251, smooth=False)

    h_macro = (
        0.22 * broad
        + 0.28 * meso
        + 0.16 * strata_ledge
        + 0.14 * shale_ridge
        + 0.08 * cell1
        + 0.04 * cell2
        + 0.08 * fine_rock
        - 0.14 * cracks
    )
    ndotl_m, _, h = shade_heightfield(h_macro, strength=3.4, pad=1)

    h_micro = 0.58 * fine_rock + 0.42 * periodic_value_noise(u, v, 144, 144, seed=257, smooth=False)
    ndotl_g, _, _ = shade_heightfield(h_micro, strength=1.85, pad=1)

    # Bright sunlit Arrakis weathered sandstone palette (mean ~146, 124, 97)
    mid_rgb = np.array([150.0, 127.0, 99.0], dtype=np.float32)
    dark_rgb = np.array([110.0, 91.0, 69.0], dtype=np.float32)
    lit_rgb = np.array([190.0, 164.0, 130.0], dtype=np.float32)
    crevice_rgb = np.array([88.0, 72.0, 54.0], dtype=np.float32)
    dust_rgb = np.array([214.0, 178.0, 122.0], dtype=np.float32)

    shade_m = np.clip((ndotl_m - LIGHT_DIR[2]) * 1.85, -1.0, 1.0)
    rgb = np.where(
        shade_m[..., None] >= 0.0,
        mid_rgb + (lit_rgb - mid_rgb) * shade_m[..., None],
        mid_rgb + (mid_rgb - dark_rgb) * shade_m[..., None],
    )

    shade_g = np.clip((ndotl_g - LIGHT_DIR[2]) * 2.15, -1.0, 1.0)
    rgb += shade_g[..., None] * np.array([16.5, 14.0, 11.0], dtype=np.float32)

    b_int = broad[1:-1, 1:-1]
    c1_int = cell1[1:-1, 1:-1]
    c2_int = cell2[1:-1, 1:-1]
    cr_int = cracks[1:-1, 1:-1]
    fr_int = fine_rock[1:-1, 1:-1]

    rgb[..., 0] += (b_int - 0.5) * 7.0 + (c1_int - 0.5) * 6.5 + (c2_int - 0.5) * 5.0 + (fr_int - 0.5) * 11.5
    rgb[..., 1] += (b_int - 0.5) * 6.0 + (c1_int - 0.5) * 5.5 + (c2_int - 0.5) * 4.2 + (fr_int - 0.5) * 10.0
    rgb[..., 2] += (b_int - 0.5) * 4.5 + (c1_int - 0.5) * 4.2 + (c2_int - 0.5) * 3.5 + (fr_int - 0.5) * 8.0

    # Sparse embedded sandstone scree chips (clean & restrained, never noisy pebbles!)
    f1_peb, edge_peb, val_peb, vx_peb, vy_peb = periodic_voronoi_grid(u_i, v_i, side=24, seed=241, jitter=0.90)
    peb_mask = ((val_peb > 0.86) & (f1_peb < 0.30)).astype(np.float32) * smoothstep(0.02, 0.14, edge_peb)
    peb_ndotl = np.clip((vx_peb * LIGHT_DIR[0] + vy_peb * LIGHT_DIR[1]) * 3.0, -1.0, 1.0)
    peb_tint = np.where(
        val_peb[..., None] > 0.93,
        np.array([174.0, 152.0, 122.0], dtype=np.float32),
        np.array([126.0, 107.0, 84.0], dtype=np.float32),
    )
    peb_rgb = peb_tint + peb_ndotl[..., None] * np.array([26.0, 22.0, 17.0], dtype=np.float32)
    rgb = rgb * (1.0 - peb_mask[..., None] * 0.42) + peb_rgb * (peb_mask[..., None] * 0.42)

    # Subtle hairline fractures + wind-blown golden sand dust tucked into pockets
    rgb = rgb * (1.0 - cr_int[..., None] * 0.28) + crevice_rgb * (cr_int[..., None] * 0.28)
    dust_in_crack = cr_int * smoothstep(0.48, 0.85, b_int) * 0.22
    rgb = rgb * (1.0 - dust_in_crack[..., None]) + dust_rgb * dust_in_crack[..., None]

    # Crisp 1-2px mineral grit (sandstone quartz + feldspar + sparse basalt flecks)
    px_grit1 = periodic_crisp_grain(u_i, v_i, TILE, seed=263)
    px_grit2 = periodic_crisp_grain(u_i, v_i, TILE // 2, seed=271)
    rgb += ((px_grit1 - 0.5) * 11.5 + (px_grit2 - 0.5) * 7.5)[..., None] * np.array([1.0, 0.90, 0.78], dtype=np.float32)

    feldspar = np.clip((px_grit1 - 0.91) / 0.09, 0.0, 1.0) * 22.0
    basalt = np.clip((0.08 - px_grit1) / 0.08, 0.0, 1.0) * 18.0
    rgb += feldspar[..., None] * np.array([1.0, 0.94, 0.82], dtype=np.float32)
    rgb -= basalt[..., None] * np.array([1.0, 0.90, 0.78], dtype=np.float32)

    return np.clip(rgb, 0.0, 255.0).astype(np.float32), h


def build_rock_macro() -> np.ndarray:
    """
    3x3 seamless macro-tile sheet (432x432 RGB) of sunlit weathered Arrakis
    sandstone bedrock plateau!
    Strictly periodic over 432x432 using coprime multi-tile frequencies
    (1, 2, 4, 5, 7, 11) so large rock plateaus NEVER repeat a 1x1 grid.
    Matches the exact mean RGB & texture grain of build_rock_base() so
    terrain_rock_alpha.png borders merge invisibly into rock interiors.
    """
    u, v = make_padded_uv(MACRO, pad=1)
    u_i = u[1:-1, 1:-1]
    v_i = v[1:-1, 1:-1]

    # Multi-tile bedrock swells & stronger natural sandstone tonal drifts (zero 144px periodicity!)
    broad = periodic_fbm(u, v, ((1, 0.38), (3, 0.36), (7, 0.26)), seed=281)
    tonal_drift = periodic_fbm(u, v, ((2, 0.45), (5, 0.35), (9, 0.20)), seed=283)
    meso = periodic_fbm(u, v, ((13, 0.38), (27, 0.34), (53, 0.28)), seed=293, smooth=True)

    # Sweeping multi-tile weathered sandstone strata bands
    warp_u = u + (periodic_fbm(u, v, ((2, 0.48), (5, 0.32), (11, 0.20)), seed=299) - 0.5) * 0.32
    warp_v = v + (periodic_fbm(u, v, ((2, 0.48), (5, 0.32), (11, 0.20)), seed=303) - 0.5) * 0.32
    strata_raw = 0.5 + 0.5 * np.sin(2.0 * math.pi * (3.0 * warp_u - 2.0 * warp_v + 0.17))
    strata_ledge = smoothstep(0.20, 0.80, strata_raw)
    shale_ridge = periodic_ridged(warp_u, warp_v, ((9, 0.48), (19, 0.32), (37, 0.20)), seed=309, power=1.55)

    # Coprime fractured sandstone slab joints (side=19, side=39 -> zero 1x1 repeat!)
    _, edge1, cell1, _, _ = periodic_voronoi_grid(u, v, side=19, seed=311, jitter=0.88)
    _, edge2, cell2, _, _ = periodic_voronoi_grid(u, v, side=39, seed=317, jitter=0.88)

    crack_gate = smoothstep(0.32, 0.76, periodic_fbm(u, v, ((3, 0.45), (5, 0.35), (9, 0.20)), seed=321))
    crack_major = (1.0 - smoothstep(0.0, 0.072, edge1)) * (0.35 + 0.65 * crack_gate)
    crack_minor = (1.0 - smoothstep(0.0, 0.058, edge2)) * (0.25 + 0.75 * crack_gate) * 0.48
    cracks = np.clip(crack_major + crack_minor, 0.0, 1.0)

    # Fine mineral texture at exact same pixel scale as build_rock_base()
    fine_rock = periodic_fbm(u, v, ((128, 0.45), (256, 0.35), (512, 0.20)), seed=327, smooth=False)

    h_macro = (
        0.24 * broad
        + 0.26 * meso
        + 0.18 * strata_ledge
        + 0.14 * shale_ridge
        + 0.08 * cell1
        + 0.04 * cell2
        + 0.06 * fine_rock
        - 0.16 * cracks
    )
    ndotl_m, _, _ = shade_heightfield(h_macro, strength=4.2, pad=1)

    h_micro = 0.58 * fine_rock + 0.42 * periodic_value_noise(u, v, MACRO, MACRO, seed=331, smooth=False)
    ndotl_g, _, _ = shade_heightfield(h_micro, strength=1.85, pad=1)

    # Exact same sunlit Arrakis sandstone palette as build_rock_base()
    mid_rgb = np.array([150.0, 127.0, 99.0], dtype=np.float32)
    dark_rgb = np.array([106.0, 87.0, 65.0], dtype=np.float32)
    lit_rgb = np.array([194.0, 168.0, 134.0], dtype=np.float32)
    crevice_rgb = np.array([84.0, 68.0, 50.0], dtype=np.float32)
    dust_rgb = np.array([216.0, 180.0, 122.0], dtype=np.float32)

    shade_m = np.clip((ndotl_m - LIGHT_DIR[2]) * 1.95, -1.0, 1.0)
    rgb = np.where(
        shade_m[..., None] >= 0.0,
        mid_rgb + (lit_rgb - mid_rgb) * shade_m[..., None],
        mid_rgb + (mid_rgb - dark_rgb) * shade_m[..., None],
    )

    shade_g = np.clip((ndotl_g - LIGHT_DIR[2]) * 2.15, -1.0, 1.0)
    rgb += shade_g[..., None] * np.array([16.5, 14.0, 11.0], dtype=np.float32)

    b_int = broad[1:-1, 1:-1]
    td_int = tonal_drift[1:-1, 1:-1]
    c1_int = cell1[1:-1, 1:-1]
    c2_int = cell2[1:-1, 1:-1]
    cr_int = cracks[1:-1, 1:-1]
    fr_int = fine_rock[1:-1, 1:-1]

    # Richer natural geological slab & mineral color variability (zero mean shift!)
    rgb[..., 0] += (td_int - 0.5) * 18.0 + (b_int - 0.5) * 11.0 + (c1_int - 0.5) * 11.5 + (c2_int - 0.5) * 7.0 + (fr_int - 0.5) * 12.0
    rgb[..., 1] += (td_int - 0.5) * 15.0 + (b_int - 0.5) * 9.5 + (c1_int - 0.5) * 9.5 + (c2_int - 0.5) * 6.0 + (fr_int - 0.5) * 10.5
    rgb[..., 2] += (td_int - 0.5) * 11.5 + (b_int - 0.5) * 7.5 + (c1_int - 0.5) * 7.2 + (c2_int - 0.5) * 4.8 + (fr_int - 0.5) * 8.5

    # Organic sparse scree patches across the 4x4 plateau (side=95, coprime to 4!)
    scree_env = smoothstep(0.32, 0.78, periodic_fbm(u_i, v_i, ((3, 0.55), (7, 0.45)), seed=337))
    f1_peb, edge_peb, val_peb, vx_peb, vy_peb = periodic_voronoi_grid(u_i, v_i, side=95, seed=341, jitter=0.90)
    peb_mask = ((val_peb > (0.89 - 0.09 * scree_env)) & (f1_peb < 0.31)).astype(np.float32) * smoothstep(0.02, 0.14, edge_peb)
    peb_ndotl = np.clip((vx_peb * LIGHT_DIR[0] + vy_peb * LIGHT_DIR[1]) * 3.0, -1.0, 1.0)
    peb_tint = np.where(
        val_peb[..., None] > 0.93,
        np.array([178.0, 156.0, 126.0], dtype=np.float32),
        np.array([122.0, 103.0, 80.0], dtype=np.float32),
    )
    peb_rgb = peb_tint + peb_ndotl[..., None] * np.array([28.0, 24.0, 18.0], dtype=np.float32)
    rgb = rgb * (1.0 - peb_mask[..., None] * 0.48) + peb_rgb * (peb_mask[..., None] * 0.48)

    # Subtle hairline fractures + wind-blown golden sand dust tucked into shallow basins
    rgb = rgb * (1.0 - cr_int[..., None] * 0.32) + crevice_rgb * (cr_int[..., None] * 0.32)
    dust_pocket = cr_int * smoothstep(0.42, 0.84, td_int) * 0.28
    sand_wisp = smoothstep(0.66, 0.94, td_int) * smoothstep(0.42, 0.84, b_int) * 0.20
    rgb = rgb * (1.0 - dust_pocket[..., None]) + dust_rgb * dust_pocket[..., None]
    rgb = rgb * (1.0 - sand_wisp[..., None]) + dust_rgb * sand_wisp[..., None]

    # Exact same 1-2px mineral sandstone grit as build_rock_base()
    px_grit1 = periodic_crisp_grain(u_i, v_i, MACRO, seed=347)
    px_grit2 = periodic_crisp_grain(u_i, v_i, MACRO // 2, seed=353)
    rgb += ((px_grit1 - 0.5) * 11.5 + (px_grit2 - 0.5) * 7.5)[..., None] * np.array([1.0, 0.90, 0.78], dtype=np.float32)

    feldspar = np.clip((px_grit1 - 0.91) / 0.09, 0.0, 1.0) * 22.0
    basalt = np.clip((0.08 - px_grit1) / 0.08, 0.0, 1.0) * 18.0
    rgb += feldspar[..., None] * np.array([1.0, 0.94, 0.82], dtype=np.float32)
    rgb -= basalt[..., None] * np.array([1.0, 0.90, 0.78], dtype=np.float32)

    return np.clip(rgb, 0.0, 255.0).astype(np.float32)


def build_spice_surfaces(
    palette: Dict[str, Tuple[float, float, float]],
    sand_rgb: np.ndarray,
) -> Tuple[np.ndarray, np.ndarray]:
    """
    Returns (thin_spice_rgb, thick_spice_rgb), both 144x144 seamlessly tileable.
    Authentic Classic Dune II / Razor dry powdery melange:
    - Thin Spice: bright, dry, sunlit powdery cinnamon-orange spice seamlessly
      dusting & saturating the desert sand (fine crisp dry sand/spice stipple,
      ZERO bumpy Voronoi nodules, ZERO dark brown cracks or mud!).
    - Thick Spice: rich, vibrant, fiery burnt-orange / vermilion dry spice drift
      with crisp fine dry crystal & sand-grain sparkle (NEVER wet brown mud!).
    """
    u, v = make_padded_uv(TILE, pad=1)
    u_i = u[1:-1, 1:-1]
    v_i = v[1:-1, 1:-1]

    # Gentle dry desert wind-ripple & powdery drift field (flat & dry, NOT lumpy!)
    broad = periodic_fbm(u, v, ((2, 0.55), (4, 0.45)), seed=401)
    warp_a = periodic_fbm(u, v, ((2, 0.55), (4, 0.30), (8, 0.15)), seed=409)
    warp_b = periodic_fbm(u, v, ((2, 0.55), (4, 0.30), (8, 0.15)), seed=413)

    # Subtle dry wind-swept sand ripples (matching desert sand geometry)
    ph1 = 2.0 * math.pi * (3.0 * u + 2.0 * v + (warp_a - 0.5) * 1.45)
    ph2 = 2.0 * math.pi * (2.0 * u + 3.0 * v - (warp_b - 0.5) * 1.35 + 0.31)
    rip = 0.55 * (0.5 + 0.42 * np.sin(ph1) + 0.08 * np.sin(2.0 * ph1)) + 0.45 * (0.5 + 0.42 * np.sin(ph2) + 0.08 * np.sin(2.0 * ph2))

    # Crisp powdery micro-grain (NO Voronoi blobs, NO cracks!)
    med_powder = periodic_fbm(u, v, ((8, 0.40), (16, 0.35), (32, 0.25)), seed=415, smooth=False)
    fine_powder = periodic_fbm(u, v, ((32, 0.45), (64, 0.35), (96, 0.20)), seed=419, smooth=False)
    px_grain = periodic_crisp_grain(u_i, v_i, TILE, seed=421)
    px_grain2 = periodic_crisp_grain(u_i, v_i, TILE // 2, seed=427)
    px_grain3 = periodic_crisp_grain(u_i, v_i, TILE, seed=431)

    # --- Thin Spice: bright dry powdery spice dusting golden desert sand ---
    h_thin = 0.36 * broad + 0.40 * rip + 0.24 * fine_powder
    ndotl_t, _, _ = shade_heightfield(h_thin, strength=1.85, pad=1)
    ndotl_tg, _, _ = shade_heightfield(fine_powder, strength=1.25, pad=1)

    thin_mid = np.array(palette["thin_mid"], dtype=np.float32)
    thin_lit = np.array(palette["thin_lit"], dtype=np.float32)
    thin_shd = np.array(palette["thin_shd"], dtype=np.float32)
    glint_col = np.array(palette["glint"], dtype=np.float32)

    sh_t = np.clip((ndotl_t - LIGHT_DIR[2]) * 1.45, -1.0, 1.0)
    thin_pure = np.where(
        sh_t[..., None] >= 0.0,
        thin_mid + (thin_lit - thin_mid) * sh_t[..., None],
        thin_mid + (thin_mid - thin_shd) * sh_t[..., None],
    )
    sh_tg = np.clip((ndotl_tg - LIGHT_DIR[2]) * 1.65, -1.0, 1.0)
    thin_pure += sh_tg[..., None] * (thin_lit - thin_shd) * 0.22

    # Crisp dry powdery stipple: golden sand grains subtly peeking through vivid dry spice dust
    # with subtle organic wind-blown powder dappling (just like Classic Dune II / Razor thin spice!)
    mp_i = med_powder[1:-1, 1:-1]
    fp_i = fine_powder[1:-1, 1:-1]
    wisp_cov = periodic_fbm(u_i * 0.9 + v_i * 0.3, v_i * 0.9 - u_i * 0.3, ((3, 0.50), (6, 0.30), (12, 0.20)), seed=443)
    dust_cov = np.clip(0.64 + (wisp_cov - 0.5) * 0.30 + (mp_i - 0.5) * 0.26 + (px_grain2 - 0.5) * 0.28 + (px_grain - 0.5) * 0.32, 0.28, 0.97)
    thin_rgb = sand_rgb * (1.0 - dust_cov[..., None]) + thin_pure * dust_cov[..., None]

    # Fine crisp 1-2px dry spice powder grain & sunlit melange sparkle
    thin_rgb += ((fp_i - 0.5) * 16.0 + (px_grain - 0.5) * 20.0 + (px_grain2 - 0.5) * 13.0)[..., None] * np.array([1.0, 0.85, 0.65], dtype=np.float32)
    # Crisp bright fiery spice specks & sunlit golden crystal glints
    spark_t = np.clip((px_grain3 - 0.87) / 0.13, 0.0, 1.0) * 38.0
    rich_fleck = np.clip((0.15 - px_grain3) / 0.15, 0.0, 1.0) * 0.38
    thin_rgb += spark_t[..., None] * glint_col
    thin_rgb = thin_rgb * (1.0 - rich_fleck[..., None]) + thin_shd * rich_fleck[..., None]

    # --- Thick Spice: rich, bright fiery-orange / vermilion dry concentrated spice drift ---
    drift_u = u + (warp_a - 0.5) * 0.20
    drift_v = v + (warp_b - 0.5) * 0.20
    wind_drift = periodic_fbm(drift_u, drift_v, ((3, 0.45), (6, 0.35), (12, 0.20)), seed=439)
    h_thick = 0.32 * wind_drift + 0.40 * rip + 0.28 * fine_powder
    ndotl_k, _, _ = shade_heightfield(h_thick, strength=2.35, pad=1)
    ndotl_kg, _, _ = shade_heightfield(fine_powder, strength=1.55, pad=1)

    thick_mid = np.array(palette["thick_mid"], dtype=np.float32)
    thick_lit = np.array(palette["thick_lit"], dtype=np.float32)
    thick_shd = np.array(palette["thick_shd"], dtype=np.float32)

    sh_k = np.clip((ndotl_k - LIGHT_DIR[2]) * 1.55, -1.0, 1.0)
    thick_rgb = np.where(
        sh_k[..., None] >= 0.0,
        thick_mid + (thick_lit - thick_mid) * sh_k[..., None],
        thick_mid + (thick_mid - thick_shd) * sh_k[..., None],
    )
    sh_kg = np.clip((ndotl_kg - LIGHT_DIR[2]) * 1.75, -1.0, 1.0)
    thick_rgb += sh_kg[..., None] * (thick_lit - thick_shd) * 0.24

    # Subtle dry powdery wind-streaks of brighter thin spice dusted across thick drifts
    wd_i = wind_drift[1:-1, 1:-1]
    dry_dust = np.clip((wd_i - 0.48) * 0.55 + (px_grain2 - 0.5) * 0.28 + (px_grain - 0.5) * 0.22, 0.0, 0.42)
    thick_rgb = thick_rgb * (1.0 - dry_dust[..., None]) + thin_lit * dry_dust[..., None]

    # Crisp dry powdery micro-grain & rich vermilion/golden sparkle (ZERO brown mud!)
    thick_rgb += ((fp_i - 0.5) * 16.0 + (px_grain - 0.5) * 20.0 + (px_grain2 - 0.5) * 12.0)[..., None] * np.array([1.0, 0.80, 0.58], dtype=np.float32)
    spark_k = np.clip((px_grain3 - 0.86) / 0.14, 0.0, 1.0) * 44.0
    deep_fleck = np.clip((0.14 - px_grain3) / 0.14, 0.0, 1.0) * 0.30
    thick_rgb += spark_k[..., None] * glint_col
    thick_rgb = thick_rgb * (1.0 - deep_fleck[..., None]) + thick_shd * deep_fleck[..., None]

    return np.clip(thin_rgb, 0.0, 255.0).astype(np.float32), np.clip(thick_rgb, 0.0, 255.0).astype(np.float32)


SPICE_PALETTES: Dict[str, Dict[str, Tuple[float, float, float]]] = {
    "standard": {
        "thin_mid": (224.0, 132.0, 48.0),
        "thin_lit": (246.0, 170.0, 84.0),
        "thin_shd": (188.0, 96.0, 26.0),
        "thick_mid": (208.0, 74.0, 18.0),
        "thick_lit": (244.0, 122.0, 36.0),
        "thick_shd": (146.0, 42.0, 10.0),
        "glint": (1.0, 0.84, 0.44),
        "bloom_glow": (248.0, 126.0, 34.0),
    },
    "green": {
        "thin_mid": (82.0, 188.0, 86.0),
        "thin_lit": (132.0, 228.0, 132.0),
        "thin_shd": (48.0, 140.0, 54.0),
        "thick_mid": (38.0, 148.0, 54.0),
        "thick_lit": (92.0, 214.0, 98.0),
        "thick_shd": (20.0, 96.0, 32.0),
        "glint": (0.68, 1.0, 0.72),
        "bloom_glow": (96.0, 232.0, 108.0),
    },
    "red": {
        "thin_mid": (224.0, 74.0, 58.0),
        "thin_lit": (248.0, 122.0, 98.0),
        "thin_shd": (172.0, 42.0, 34.0),
        "thick_mid": (190.0, 34.0, 30.0),
        "thick_lit": (242.0, 82.0, 64.0),
        "thick_shd": (122.0, 16.0, 18.0),
        "glint": (1.0, 0.68, 0.58),
        "bloom_glow": (248.0, 78.0, 58.0),
    },
    "palelilac": {
        "thin_mid": (174.0, 138.0, 224.0),
        "thin_lit": (214.0, 186.0, 248.0),
        "thin_shd": (130.0, 94.0, 182.0),
        "thick_mid": (126.0, 80.0, 192.0),
        "thick_lit": (182.0, 140.0, 238.0),
        "thick_shd": (78.0, 42.0, 136.0),
        "glint": (0.92, 0.86, 1.0),
        "bloom_glow": (196.0, 154.0, 248.0),
    },
    "white": {
        "thin_mid": (206.0, 224.0, 242.0),
        "thin_lit": (238.0, 248.0, 255.0),
        "thin_shd": (162.0, 186.0, 212.0),
        "thick_mid": (158.0, 188.0, 218.0),
        "thick_lit": (216.0, 236.0, 252.0),
        "thick_shd": (104.0, 136.0, 170.0),
        "glint": (0.96, 0.99, 1.0),
        "bloom_glow": (224.0, 242.0, 255.0),
    },
}


# ---------------------------------------------------------------------------
# Concrete Slabs (0x00, 0x01, 0x02) — crisp 144x144 architectural detail
# ---------------------------------------------------------------------------

def build_slabs(rock_rgb: np.ndarray, sand_rgb: np.ndarray) -> Tuple[np.ndarray, np.ndarray, np.ndarray]:
    """Returns (slab_half_destroyed, slab_destroyed, slab_clean) at 144x144."""
    u, v = make_padded_uv(TILE, pad=1)
    u_i = u[1:-1, 1:-1]
    v_i = v[1:-1, 1:-1]
    px = np.arange(TILE, dtype=np.float32)
    X, Y = np.meshgrid(px, px)

    # Fine sunlit concrete aggregate grain + crisp surface micro-relief
    grain_m = periodic_fbm(u, v, ((8, 0.40), (16, 0.35), (32, 0.25)), seed=301, smooth=False)
    grain_f = periodic_fbm(u, v, ((48, 0.50), (96, 0.50)), seed=305, smooth=False)
    ndotl_c, _, _ = shade_heightfield(0.45 * grain_m + 0.55 * grain_f, strength=1.8, pad=1)
    px_agg = periodic_crisp_grain(u_i, v_i, TILE, seed=307)
    px_agg2 = periodic_crisp_grain(u_i, v_i, TILE // 2, seed=311)

    gm_i = grain_m[1:-1, 1:-1]
    gf_i = grain_f[1:-1, 1:-1]

    # Bright sunlit weathered military concrete (~164, 157, 144)
    concrete = np.zeros((TILE, TILE, 3), dtype=np.float32)
    concrete[..., 0] = 164.0 + (gm_i - 0.5) * 16.0 + (gf_i - 0.5) * 12.0 + (px_agg2 - 0.5) * 10.0 + (px_agg - 0.5) * 14.0
    concrete[..., 1] = 157.0 + (gm_i - 0.5) * 15.0 + (gf_i - 0.5) * 11.5 + (px_agg2 - 0.5) * 9.5 + (px_agg - 0.5) * 13.0
    concrete[..., 2] = 144.0 + (gm_i - 0.5) * 13.5 + (gf_i - 0.5) * 10.5 + (px_agg2 - 0.5) * 8.5 + (px_agg - 0.5) * 11.5

    sh_c = np.clip((ndotl_c - LIGHT_DIR[2]) * 2.2, -1.0, 1.0)
    concrete += sh_c[..., None] * np.array([15.0, 14.0, 12.5], dtype=np.float32)

    # Fine aggregate quartz/gravel flecks
    concrete += np.clip((px_agg - 0.90) / 0.10, 0.0, 1.0)[..., None] * np.array([22.0, 21.0, 19.0], dtype=np.float32)
    concrete -= np.clip((0.09 - px_agg) / 0.09, 0.0, 1.0)[..., None] * np.array([20.0, 19.0, 17.0], dtype=np.float32)

    # Subtle hairline surface stress wear across concrete
    _, hair_e, _, _, _ = periodic_voronoi_grid(u_i, v_i, side=5, seed=317, jitter=0.90)
    hair_gate = smoothstep(0.55, 0.82, gm_i)
    hairline = (1.0 - smoothstep(0.0, 0.025, hair_e)) * hair_gate * 0.24
    concrete *= (1.0 - hairline[..., None])

    # Crisp beveled outer armor border (scaled to 144px: 8px chamfer + 2px outer groove)
    bevel_w = 8
    d_top = Y
    d_left = X
    d_bot = (TILE - 1) - Y
    d_right = (TILE - 1) - X

    b_top = (d_top >= 2) & (d_top < bevel_w) & (X >= d_top) & (X <= TILE - 1 - d_top)
    b_left = (d_left >= 2) & (d_left < bevel_w) & (Y > d_left) & (Y < TILE - 1 - d_left)
    b_bot = (d_bot >= 2) & (d_bot < bevel_w) & (X >= d_bot) & (X <= TILE - 1 - d_bot)
    b_right = (d_right >= 2) & (d_right < bevel_w) & (Y > d_right) & (Y < TILE - 1 - d_right)

    # Inner crisp highlight line along top/left bevel crest and subtle inner groove
    concrete[b_top] += np.array([30.0, 28.0, 24.0], dtype=np.float32)
    concrete[b_left] += np.array([20.0, 19.0, 16.0], dtype=np.float32)
    concrete[b_bot] -= np.array([34.0, 31.0, 27.0], dtype=np.float32)
    concrete[b_right] -= np.array([26.0, 24.0, 21.0], dtype=np.float32)

    # Sharp specular chamfer highlight right at the inner bevel lip
    inner_lit = ((Y == bevel_w) & (X >= bevel_w) & (X <= TILE - 1 - bevel_w)) | ((X == bevel_w) & (Y >= bevel_w) & (Y <= TILE - 1 - bevel_w))
    inner_shd = ((Y == TILE - 1 - bevel_w) & (X >= bevel_w) & (X <= TILE - 1 - bevel_w)) | ((X == TILE - 1 - bevel_w) & (Y >= bevel_w) & (Y <= TILE - 1 - bevel_w))
    concrete[inner_lit] -= np.array([10.0, 9.0, 8.0], dtype=np.float32)
    concrete[inner_shd] += np.array([12.0, 11.0, 9.0], dtype=np.float32)

    # Dark crisp perimeter expansion seam (2px)
    perimeter = (X <= 1) | (Y <= 1) | (X >= TILE - 2) | (Y >= TILE - 2)
    concrete[perimeter] *= 0.62

    # Crisp 2x2 internal expansion seams at center (70..73) with beveled lips
    mid = TILE // 2  # 72
    seam_core = ((Y >= mid - 1) & (Y <= mid)) | ((X >= mid - 1) & (X <= mid))
    seam_shd = (((Y == mid - 2) | (X == mid - 2)) & (~perimeter))
    seam_lit = (((Y >= mid + 1) & (Y <= mid + 2)) | ((X >= mid + 1) & (X <= mid + 2))) & (~perimeter) & (~seam_core)
    concrete[seam_shd] -= np.array([18.0, 17.0, 15.0], dtype=np.float32)
    concrete[seam_core] *= 0.64
    concrete[seam_lit] += np.array([16.0, 15.0, 13.0], dtype=np.float32)

    # Subtle recessed quadrant panel inlays (machined reinforcement lines)
    for qx in (0, mid):
        for qy in (0, mid):
            x0, x1 = qx + 12, qx + mid - 13
            y0, y1 = qy + 12, qy + mid - 13
            in_box_top = (Y == y0) & (X >= x0) & (X <= x1)
            in_box_left = (X == x0) & (Y >= y0) & (Y <= y1)
            in_box_bot = (Y == y1) & (X >= x0) & (X <= x1)
            in_box_right = (X == x1) & (Y >= y0) & (Y <= y1)
            concrete[in_box_top | in_box_left] -= np.array([14.0, 13.0, 11.0], dtype=np.float32)
            concrete[in_box_bot | in_box_right] += np.array([12.0, 11.0, 9.0], dtype=np.float32)

    # Recessed industrial anchor bolt plates in corners and center intersections
    bolt_pts = [
        (19, 19), (TILE - 20, 19), (19, TILE - 20), (TILE - 20, TILE - 20),
        (mid - 14, mid - 14), (mid + 13, mid - 14), (mid - 14, mid + 13), (mid + 13, mid + 13),
        (mid - 14, 19), (mid + 13, 19), (mid - 14, TILE - 20), (mid + 13, TILE - 20),
        (19, mid - 14), (19, mid + 13), (TILE - 20, mid - 14), (TILE - 20, mid + 13),
    ]
    for bx, by in bolt_pts:
        dx_b = X - bx
        dy_b = Y - by
        d = np.sqrt(dx_b * dx_b + dy_b * dy_b)
        # Recessed socket ring
        ring = (d <= 5.5) & (d >= 3.2)
        concrete[ring] *= 0.80
        # Raised bolt head with NW specular highlight and SE shadow
        head = d < 3.2
        b_lit = head & ((dx_b + dy_b) < 0.0)
        b_shd = head & ((dx_b + dy_b) >= 0.0)
        concrete[b_lit] = concrete[b_lit] * 0.45 + np.array([202.0, 194.0, 180.0], dtype=np.float32) * 0.55
        concrete[b_shd] = concrete[b_shd] * 0.45 + np.array([92.0, 86.0, 78.0], dtype=np.float32) * 0.55
        # Crisp socket rim highlight on SE side
        rim_hi = (d > 4.8) & (d <= 6.2) & ((dx_b + dy_b) > 1.0)
        concrete[rim_hi] += np.array([16.0, 15.0, 12.0], dtype=np.float32)

    # Wind-blown sunlit golden desert sand grit tucked into expansion seams & outer bevels
    dust_n = periodic_fbm(u_i, v_i, ((6, 0.50), (16, 0.30), (32, 0.20)), seed=313, smooth=False)
    near_seam = (
        (np.abs(Y - mid) <= 4)
        | (np.abs(X - mid) <= 4)
        | (X <= 6) | (Y <= 6) | (X >= TILE - 7) | (Y >= TILE - 7)
    ).astype(np.float32)
    seam_dust = near_seam * smoothstep(0.32, 0.85, dust_n) * 0.32
    concrete = concrete * (1.0 - seam_dust[..., None]) + sand_rgb * seam_dust[..., None]

    slab_clean = np.clip(concrete, 0.0, 255.0).astype(np.float32)

    # --- 0x00: Half-destroyed slab (crisp shattered concrete + blast pit + rebar!) ---
    slab_half = slab_clean.copy()
    _, vor_e, vor_c, _, _ = periodic_voronoi_grid(u_i, v_i, side=5, seed=331, jitter=0.88)
    _, vor_e2, _, _, _ = periodic_voronoi_grid(u_i, v_i, side=10, seed=337, jitter=0.88)

    blast_d = np.sqrt((u_i - 0.59) ** 2 + (v_i - 0.43) ** 2)
    blast_ang = np.arctan2(v_i - 0.43, u_i - 0.59)
    radial_crk = (1.0 - smoothstep(0.0, 0.11, np.abs(np.sin(blast_ang * 4.5 + (gm_i - 0.5) * 3.0)))) * smoothstep(0.54, 0.12, blast_d)
    vor_crk = (1.0 - smoothstep(0.0, 0.065, vor_e)) * smoothstep(0.62, 0.16, blast_d)
    fine_crk = (1.0 - smoothstep(0.0, 0.055, vor_e2)) * smoothstep(0.45, 0.14, blast_d) * 0.65
    cracks_active = np.clip(np.maximum(radial_crk * 0.85, np.maximum(vor_crk, fine_crk)), 0.0, 1.0)

    # Broken-out jagged hole revealing bedrock + sand
    chip_mask = smoothstep(0.26, 0.14, blast_d + (gm_i - 0.5) * 0.16 + (gf_i - 0.5) * 0.05)
    # Crisp fractured concrete lip right around broken edge
    chip_lip = smoothstep(0.29, 0.20, blast_d + (gm_i - 0.5) * 0.16) * (1.0 - chip_mask)
    lip_lit = chip_lip * np.clip(((u_i - 0.59) * LIGHT_DIR[0] + (v_i - 0.43) * LIGHT_DIR[1]) * 4.0, -1.0, 1.0)

    slab_half = slab_half * (1.0 - cracks_active[..., None] * 0.72) + np.array([48.0, 41.0, 34.0], dtype=np.float32) * (cracks_active[..., None] * 0.72)
    slab_half += lip_lit[..., None] * np.array([42.0, 38.0, 32.0], dtype=np.float32)

    under = rock_rgb * 0.72 + sand_rgb * 0.28
    slab_half = slab_half * (1.0 - chip_mask[..., None]) + under * chip_mask[..., None]

    # Exposed rusted rebar rods poking across the blast hole
    for (x1, y1, x2, y2) in [(70, 52, 98, 66), (76, 74, 102, 56), (68, 63, 92, 72)]:
        dx_r, dy_r = x2 - x1, y2 - y1
        ln = math.hypot(dx_r, dy_r)
        t_r = np.clip(((X - x1) * dx_r + (Y - y1) * dy_r) / (ln * ln), 0.0, 1.0)
        dist_r = np.hypot(X - (x1 + t_r * dx_r), Y - (y1 + t_r * dy_r))
        bar = (dist_r <= 1.35).astype(np.float32) * chip_mask
        bar_shd = (np.hypot(X - 2 - (x1 + t_r * dx_r), Y - 2 - (y1 + t_r * dy_r)) <= 1.5).astype(np.float32) * chip_mask * (1.0 - bar)
        slab_half *= (1.0 - bar_shd[..., None] * 0.42)
        slab_half = slab_half * (1.0 - bar[..., None]) + np.array([96.0, 68.0, 52.0], dtype=np.float32) * bar[..., None]

    scorch = smoothstep(0.40, 0.08, blast_d + (gf_i - 0.5) * 0.08) * 0.34
    slab_half = slab_half * (1.0 - scorch[..., None]) + np.array([40.0, 33.0, 26.0], dtype=np.float32) * scorch[..., None]
    slab_half = np.clip(slab_half, 0.0, 255.0).astype(np.float32)

    # --- 0x01: Destroyed slab (shattered angular concrete chunks over bedrock + seamless edges!) ---
    edge_blend = smoothstep(0.03, 0.22, np.minimum(np.minimum(u_i, 1.0 - u_i), np.minimum(v_i, 1.0 - v_i)))
    slab_dest = rock_rgb * (1.0 - 0.22 * edge_blend[..., None]) + sand_rgb * (0.22 * edge_blend[..., None])
    chunk_keep = (vor_c > 0.52).astype(np.float32) * smoothstep(0.03, 0.11, vor_e)
    chunk_keep *= smoothstep(0.05, 0.18, np.minimum(np.minimum(u_i, 1.0 - u_i), np.minimum(v_i, 1.0 - v_i)))
    chunk_shd = np.roll(np.roll(chunk_keep, 4, axis=0), 4, axis=1)
    slab_dest *= (1.0 - chunk_shd[..., None] * 0.42)

    # Give each surviving broken slab chunk crisp lit NW / shaded SE bevel edges
    chunk_lit = np.clip(chunk_keep - np.roll(np.roll(chunk_keep, 2, axis=0), 2, axis=1), 0.0, 1.0)
    chunk_dark = np.clip(chunk_keep - np.roll(np.roll(chunk_keep, -2, axis=0), -2, axis=1), 0.0, 1.0)
    chunk_col = slab_clean * 0.92 + chunk_lit[..., None] * 36.0 - chunk_dark[..., None] * 36.0
    slab_dest = slab_dest * (1.0 - chunk_keep[..., None]) + chunk_col * chunk_keep[..., None]

    c_dist = np.sqrt((u_i - 0.5) ** 2 + (v_i - 0.5) ** 2)
    scorch2 = smoothstep(0.42, 0.06, c_dist + (gm_i - 0.5) * 0.14) * 0.40 * edge_blend
    slab_dest = slab_dest * (1.0 - scorch2[..., None]) + np.array([38.0, 31.0, 24.0], dtype=np.float32) * scorch2[..., None]
    slab_dest = np.clip(slab_dest, 0.0, 255.0).astype(np.float32)

    return slab_half, slab_dest, slab_clean


# ---------------------------------------------------------------------------
# Autotile Generators (144x144 Rock, Dunes, Mountain, Spice, ThickSpice)
# ---------------------------------------------------------------------------

def build_rock_alpha_tile(
    mask: int,
    rock_rgb: np.ndarray,
) -> Tuple[np.ndarray, np.ndarray]:
    """
    True-HD 144x144 RGBA rock border autotile (mask 0..14; mask 15 is transparent in
    terrain_rock_alpha.png since C++ draws terrain_rock_macro.png for RockFull).
    Returns (rgb [0..255 float32], alpha [0..1 float32]).
    - Smooth diagonal corners & gently tapered 1-tile peninsulas (NO mini half-circles!)
    - Tight inset (0.052) so rock meets adjacent RockFull cleanly without giant square teeth
    - Outside rock rim is 100% transparent so terrain_sand_macro.png flows continuously right
      up to the curved sandstone rim with ZERO tonal seam
    - Cast shadow strictly fades to alpha=0 well before exposed borders (zero square shadow!)
    """
    if mask == 0x0F:
        return np.zeros((TILE, TILE, 3), dtype=np.float32), np.zeros((TILE, TILE), dtype=np.float32)

    u, v = make_padded_uv(TILE, pad=1)
    u_i = u[1:-1, 1:-1]
    v_i = v[1:-1, 1:-1]

    inset = 0.044
    corner_p = 1.36
    p_cap = 1.54
    p_island = 1.64
    cap_start = 0.44

    sdf = autotile_sdf(
        u, v, mask,
        inset=inset,
        corner_p=corner_p,
        p_cap=p_cap,
        p_island=p_island,
        cap_start=cap_start,
    )

    # Organic rugged sandstone edge cragging (damped smoothly near exposed borders so edges
    # undulate naturally like real desert mesas without straight clipping or large inner-corner steps!)
    exp_d = exposed_edge_distance(u, v, mask)
    crag_env = smoothstep(0.010, 0.056, exp_d)
    crag_macro = periodic_fbm(u, v, ((3, 0.50), (6, 0.30), (12, 0.20)), seed=503) - 0.51
    crag_ridge = periodic_ridged(u, v, ((4, 0.55), (8, 0.30), (16, 0.15)), seed=507, power=1.6) - 0.50
    crag_micro = periodic_fbm(u, v, ((24, 0.55), (48, 0.45)), seed=509, smooth=False) - 0.50
    crag_total = (crag_macro * 0.080 + crag_ridge * 0.032 + crag_micro * 0.020) * crag_env
    sdf_p = sdf + crag_total

    # Stepped sedimentary sandstone cliff terrace profile (carved naturally inward from rim)
    ramp = smoothstep(-0.014, 0.114, sdf_p)
    terrace = ramp + 0.068 * np.sin(ramp * 2.0 * math.pi) * (ramp * (1.0 - ramp) * 4.0)
    slope_crag = (periodic_ridged(u, v, ((12, 0.55), (24, 0.45)), seed=515) - 0.5) * 0.18
    slope_band = ramp * (1.0 - ramp) * 4.0
    rock_h_pad = np.clip(terrace + slope_crag * slope_band, 0.0, 1.0)

    ndotl, _, rock_h = shade_heightfield(rock_h_pad, strength=12.0, pad=1)

    # Crisp anti-aliased sandstone rock coverage (1.0 inside plateau, 0.0 in open sand)
    rock_edge_guard = exposed_border_fade(u_i, v_i, mask, zero_margin=0.010, full_margin=0.028)
    rock_cov = smoothstep(0.10, 0.30, rock_h) * rock_edge_guard

    # Sculpted sunlit NW rim & warm SE beveled sandstone slope
    rock_lit = rock_rgb.copy()
    cliff_band = smoothstep(0.04, 0.24, rock_h) * (1.0 - smoothstep(0.76, 0.98, rock_h))
    light_delta = ndotl - LIGHT_DIR[2]

    lit = np.clip(light_delta * 2.30, 0.0, 1.0) * cliff_band
    rock_lit += lit[..., None] * np.array([60.0, 50.0, 35.0], dtype=np.float32)

    shd = np.clip(-light_delta * 2.30, 0.0, 1.0) * cliff_band
    rock_lit -= shd[..., None] * np.array([58.0, 49.0, 38.0], dtype=np.float32)

    # Subtle dark contact lip right at the stone foot
    base_seam = smoothstep(0.04, 0.17, rock_h) * (1.0 - smoothstep(0.17, 0.32, rock_h))
    rock_lit -= base_seam[..., None] * np.array([22.0, 18.0, 13.0], dtype=np.float32)
    rock_lit = np.clip(rock_lit, 0.0, 255.0)

    # Soft organic cast shadow onto sand SE of exposed rock rim —
    # strictly fades to alpha=0 well BEFORE any exposed tile edge (by 0.036!)
    u_sh = u_i - 0.034
    v_sh = v_i - 0.034
    sdf_sh = autotile_sdf(
        u_sh, v_sh, mask,
        inset=inset,
        corner_p=corner_p,
        p_cap=p_cap,
        p_island=p_island,
        cap_start=cap_start,
    )
    crag_sh = (
        (periodic_fbm(u_sh, v_sh, ((3, 0.50), (6, 0.30), (12, 0.20)), seed=503) - 0.51) * 0.080
        + (periodic_ridged(u_sh, v_sh, ((4, 0.55), (8, 0.30), (16, 0.15)), seed=507, power=1.6) - 0.50) * 0.032
    )
    caster = smoothstep(-0.012, 0.065, sdf_sh + crag_sh)

    fade_e = exposed_border_fade(u_i, v_i, mask, zero_margin=0.036, full_margin=0.095)
    a_shd = np.clip(caster * (1.0 - rock_cov) * fade_e, 0.0, 1.0) * 0.28
    shd_rgb = np.array([72.0, 52.0, 30.0], dtype=np.float32)

    # Layer 1: soft cast shadow
    a_cur = a_shd
    rgb_cur = np.broadcast_to(shd_rgb, (TILE, TILE, 3)).copy()

    # Layer 2: opaque sculpted rock OVER cast shadow
    a_next = rock_cov + a_cur * (1.0 - rock_cov)
    rgb_cur = (
        rock_lit * rock_cov[..., None] + rgb_cur * (a_cur * (1.0 - rock_cov))[..., None]
    ) / np.maximum(a_next[..., None], 1e-5)
    a_cur = a_next

    # Layer 3: sparse 3D-shaded sandstone talus pebbles scattered along cliff foot (strictly inside fade_e!)
    f1_t, _, val_t, vx_t, vy_t = periodic_voronoi_grid(u_i, v_i, side=22, seed=521, jitter=0.90)
    sdf_pi = sdf_p[1:-1, 1:-1]
    skirt = smoothstep(-0.048, 0.012, sdf_pi) * (1.0 - smoothstep(0.012, 0.070, sdf_pi)) * fade_e
    talus_rad = 0.20 + 0.13 * ((val_t * 17.3) % 1.0)
    talus_keep = (val_t > 0.64).astype(np.float32) * skirt
    talus_core = (1.0 - smoothstep(talus_rad * 0.50, talus_rad, f1_t)) * talus_keep
    talus_ndotl = np.clip((vx_t * LIGHT_DIR[0] + vy_t * LIGHT_DIR[1]) / np.maximum(talus_rad, 1e-4) * 1.4, -1.0, 1.0)
    talus_col = np.clip(rock_rgb * 0.96 + talus_ndotl[..., None] * np.array([40.0, 34.0, 25.0], dtype=np.float32), 0.0, 255.0)
    a_tal = talus_core * 0.86

    a_next = a_tal + a_cur * (1.0 - a_tal)
    rgb_cur = (
        talus_col * a_tal[..., None] + rgb_cur * (a_cur * (1.0 - a_tal))[..., None]
    ) / np.maximum(a_next[..., None], 1e-5)
    a_cur = a_next

    return np.clip(rgb_cur, 0.0, 255.0).astype(np.float32), np.clip(a_cur, 0.0, 1.0).astype(np.float32)


def build_rock_concave_fillet(
    corner_idx: int,
    rock_rgb: np.ndarray,
) -> Tuple[np.ndarray, np.ndarray]:
    """
    Cells 16..19 of terrain_rock_alpha.png (NW, NE, SE, SW concave inner-corner slots).
    Left cleanly transparent (alpha = 0) because each rock border tile has a ~6px inset
    margin for organic cragging & anti-aliasing, so drawing an opaque rock/shadow dot
    on the adjacent Sand corner creates a detached '+' checkerboard mark (and floats in
    open sand when the diagonal tile is Sand, e.g., next to a 1-tile rock island).
    Keeping cells 16..19 transparent guarantees spotless sand at every inner elbow!
    """
    _ = corner_idx, rock_rgb
    return np.zeros((TILE, TILE, 3), dtype=np.float32), np.zeros((TILE, TILE), dtype=np.float32)


def build_rock_alpha_sheet(rock_rgb: np.ndarray) -> Image.Image:
    """
    20x1 RGBA32 sprite strip (2880x144):
      Cells 0..14  : Rock border autotiles (4-bit cardinal mask 0..14) over alpha=0 sand
      Cell  15     : Fully transparent (RockFull uses terrain_rock_macro.png)
      Cells 16..19 : NW, NE, SE, SW concave inner-corner fillets for Sand tiles
    """
    sheet = np.zeros((TILE, 20 * TILE, 4), dtype=np.uint8)
    for m in range(15):
        rgb, alpha = build_rock_alpha_tile(m, rock_rgb)
        sheet[:, m * TILE : (m + 1) * TILE] = to_uint8_rgba(rgb, alpha * 255.0)
    # Cell 15 stays all-zero (transparent)
    for c in range(4):
        rgb, alpha = build_rock_concave_fillet(c, rock_rgb)
        col = 16 + c
        sheet[:, col * TILE : (col + 1) * TILE] = to_uint8_rgba(rgb, alpha * 255.0)
    return Image.fromarray(sheet, mode="RGBA")


def build_rock_autotile(mask: int, sand_rgb: np.ndarray, rock_rgb: np.ndarray) -> np.ndarray:
    """
    Fallback RGB rock autotile for terrain.png: composites the exact same smooth
    terrain_rock_alpha tile over sand_rgb so fallback rendering matches 100%.
    """
    if mask == 0x0F:
        return rock_rgb.copy()
    fg_rgb, fg_a = build_rock_alpha_tile(mask, rock_rgb)
    rgb = sand_rgb * (1.0 - fg_a[..., None]) + fg_rgb * fg_a[..., None]
    return np.clip(rgb, 0.0, 255.0).astype(np.float32)


def build_sand_macro() -> np.ndarray:
    """
    4x4 seamless macro-tile sheet (576x576 RGB) of sunlit Arrakis desert sand!
    Strictly periodic over 576x576 with coprime frequencies (1, 3, 5, 7, 11, 15)
    so open desert NEVER repeats on a 1-tile grid and shows natural multi-tile
    wind-swept variability!
    Matches the exact mean brightness & palette of TerrainTile_Sand (0x03) so it
    blends invisibly next to Rock, Dune, and Spice border tiles.
    """
    u, v = make_padded_uv(MACRO, pad=1)
    u_i = u[1:-1, 1:-1]
    v_i = v[1:-1, 1:-1]

    # Large sweeping multi-tile wind swells & warm/pale desert sand drifts
    swell_macro = periodic_fbm(u, v, ((1, 0.38), (3, 0.36), (5, 0.26)), seed=161)
    tonal_drift = periodic_fbm(u, v, ((2, 0.42), (5, 0.36), (9, 0.22)), seed=167)

    # Organic wind-carved sand micro-ripples that drift and fade across 2-4 tiles
    warp_a = periodic_fbm(u, v, ((3, 0.45), (7, 0.35), (15, 0.20)), seed=173)
    warp_b = periodic_fbm(u, v, ((3, 0.45), (5, 0.35), (13, 0.20)), seed=179)
    ripple_env = smoothstep(0.20, 0.78, periodic_fbm(u, v, ((3, 0.45), (7, 0.35), (11, 0.20)), seed=181))

    # Multi-tile ripple frequencies (coprime to 4 -> never repeating every 144px!)
    phase1 = 2.0 * math.pi * (15.0 * u + 7.0 * v + (warp_a - 0.5) * 2.6)
    phase2 = 2.0 * math.pi * (7.0 * u + 15.0 * v - (warp_b - 0.5) * 2.4 + 0.41)
    w1 = 0.5 + 0.38 * np.sin(phase1) + 0.12 * np.sin(2.0 * phase1 - 0.5)
    w2 = 0.5 + 0.38 * np.sin(phase2) + 0.12 * np.sin(2.0 * phase2 - 0.4)
    ripples = (0.58 * w1 + 0.42 * w2) * (0.14 + 0.86 * ripple_env)

    # Crisp tactile micro-grain at exact same pixel scale as 144x144 sand_base
    med_grit = periodic_fbm(u, v, ((64, 0.40), (128, 0.35), (256, 0.25)), seed=191, smooth=False)
    fine_grit = periodic_value_noise(u, v, 384, 384, seed=193, smooth=False)
    px_grain = periodic_crisp_grain(u_i, v_i, MACRO, seed=197)
    px_grain2 = periodic_crisp_grain(u_i, v_i, MACRO // 2, seed=199)

    # Multi-tile wind swells + shifting ripples + fine sand micro-relief
    h_macro = 0.46 * swell_macro + 0.36 * ripples + 0.18 * med_grit
    ndotl_m, _, _ = shade_heightfield(h_macro, strength=3.35, pad=1)

    h_micro = 0.48 * med_grit + 0.52 * fine_grit
    ndotl_g, _, _ = shade_heightfield(h_micro, strength=1.60, pad=1)

    # Exact same bright warm sunlit Arrakis gold palette as build_sand_base()
    base_rgb = np.array([220.0, 181.0, 121.0], dtype=np.float32)
    shadow_rgb = np.array([188.0, 146.0, 86.0], dtype=np.float32)
    lit_rgb = np.array([245.0, 211.0, 151.0], dtype=np.float32)

    shade_m = np.clip((ndotl_m - LIGHT_DIR[2]) * 2.05, -1.0, 1.0)
    rgb = np.where(
        shade_m[..., None] >= 0.0,
        base_rgb + (lit_rgb - base_rgb) * shade_m[..., None],
        base_rgb + (base_rgb - shadow_rgb) * shade_m[..., None],
    )

    shade_g = np.clip((ndotl_g - LIGHT_DIR[2]) * 2.15, -1.0, 1.0)
    rgb += shade_g[..., None] * np.array([16.5, 14.0, 10.5], dtype=np.float32)

    # Stronger natural multi-tile warm/pale desert sand tonal drifts (zero mean shift!)
    td_int = tonal_drift[1:-1, 1:-1]
    sw_int = swell_macro[1:-1, 1:-1]
    m_int = med_grit[1:-1, 1:-1]
    rgb[..., 0] += (td_int - 0.5) * 19.0 + (sw_int - 0.5) * 11.5 + (m_int - 0.5) * 11.0 + (px_grain2 - 0.5) * 9.5 + (px_grain - 0.5) * 13.5
    rgb[..., 1] += (td_int - 0.5) * 15.5 + (sw_int - 0.5) * 9.5 + (m_int - 0.5) * 9.5 + (px_grain2 - 0.5) * 8.0 + (px_grain - 0.5) * 11.5
    rgb[..., 2] += (td_int - 0.5) * 11.0 + (sw_int - 0.5) * 7.0 + (m_int - 0.5) * 7.5 + (px_grain2 - 0.5) * 6.5 + (px_grain - 0.5) * 8.5

    glint = np.clip((px_grain - 0.92) / 0.08, 0.0, 1.0) * 24.0
    dark_speck = np.clip((0.065 - px_grain) / 0.065, 0.0, 1.0) * 16.0
    rgb += glint[..., None] * np.array([1.0, 0.96, 0.84], dtype=np.float32)
    rgb -= dark_speck[..., None] * np.array([1.0, 0.88, 0.70], dtype=np.float32)

    # Organic scattered desert pebble / gravel patches across the 4x4 field (side=85, coprime to 4!)
    peb_patch = smoothstep(0.36, 0.76, periodic_fbm(u_i, v_i, ((3, 0.55), (7, 0.45)), seed=205))
    f1, _, cval, vx, vy = periodic_voronoi_grid(u_i, v_i, side=85, seed=209, jitter=0.88)
    peb_rad = 0.17 + 0.12 * ((cval * 13.7) % 1.0)
    peb_keep = ((cval > (0.925 - 0.105 * peb_patch))).astype(np.float32)
    peb_core = (1.0 - smoothstep(peb_rad * 0.55, peb_rad * 1.05, f1)) * peb_keep
    peb_dir = (vx * LIGHT_DIR[0] + vy * LIGHT_DIR[1]) / np.maximum(peb_rad, 1e-4)
    peb_col = np.where(
        peb_dir[..., None] >= 0.0,
        np.array([232.0, 198.0, 142.0], dtype=np.float32),
        np.array([140.0, 106.0, 62.0], dtype=np.float32),
    )
    peb_shd = smoothstep(peb_rad * 1.55, peb_rad * 0.85, f1) * np.clip(-peb_dir, 0.0, 1.0) * peb_keep * (1.0 - peb_core)
    rgb *= (1.0 - peb_shd[..., None] * 0.28)
    rgb = rgb * (1.0 - peb_core[..., None] * 0.76) + peb_col * (peb_core[..., None] * 0.76)

    return np.clip(rgb, 0.0, 255.0).astype(np.float32)


def build_spice_macros(
    palette: Dict[str, Tuple[float, float, float]],
    sand_macro_rgb: np.ndarray,
) -> Tuple[np.ndarray, np.ndarray]:
    """
    4x4 seamless macro-tile sheets (576x576 RGB) for Thin Spice Full (0x43) and
    Thick Spice Full (0x53), eliminating homogenous orange fields with natural
    wind-drifted melange variations, subtle sand-dusted wisps, and rich dry
    concentrated pockets while matching exact edge RGB of build_spice_surfaces()!
    """
    u, v = make_padded_uv(MACRO, pad=1)
    u_i = u[1:-1, 1:-1]
    v_i = v[1:-1, 1:-1]

    broad = periodic_fbm(u, v, ((1, 0.36), (3, 0.36), (7, 0.28)), seed=451)
    tonal = periodic_fbm(u, v, ((2, 0.45), (5, 0.35), (9, 0.20)), seed=457)
    warp_a = periodic_fbm(u, v, ((3, 0.50), (7, 0.32), (13, 0.18)), seed=461)
    warp_b = periodic_fbm(u, v, ((3, 0.50), (5, 0.32), (11, 0.18)), seed=463)

    ph1 = 2.0 * math.pi * (11.0 * u + 7.0 * v + (warp_a - 0.5) * 2.4)
    ph2 = 2.0 * math.pi * (7.0 * u + 11.0 * v - (warp_b - 0.5) * 2.2 + 0.31)
    rip = 0.55 * (0.5 + 0.42 * np.sin(ph1) + 0.08 * np.sin(2.0 * ph1)) + 0.45 * (0.5 + 0.42 * np.sin(ph2) + 0.08 * np.sin(2.0 * ph2))

    med_powder = periodic_fbm(u, v, ((32, 0.40), (64, 0.35), (128, 0.25)), seed=467, smooth=False)
    fine_powder = periodic_fbm(u, v, ((128, 0.45), (256, 0.35), (384, 0.20)), seed=479, smooth=False)
    px_grain = periodic_crisp_grain(u_i, v_i, MACRO, seed=487)
    px_grain2 = periodic_crisp_grain(u_i, v_i, MACRO // 2, seed=491)
    px_grain3 = periodic_crisp_grain(u_i, v_i, MACRO, seed=499)

    thin_mid = np.array(palette["thin_mid"], dtype=np.float32)
    thin_lit = np.array(palette["thin_lit"], dtype=np.float32)
    thin_shd = np.array(palette["thin_shd"], dtype=np.float32)
    thick_mid = np.array(palette["thick_mid"], dtype=np.float32)
    thick_lit = np.array(palette["thick_lit"], dtype=np.float32)
    thick_shd = np.array(palette["thick_shd"], dtype=np.float32)
    glint_col = np.array(palette["glint"], dtype=np.float32)

    # --- Thin Spice 4x4 Macro ---
    h_thin = 0.36 * broad + 0.40 * rip + 0.24 * fine_powder
    ndotl_t, _, _ = shade_heightfield(h_thin, strength=2.25, pad=1)
    ndotl_tg, _, _ = shade_heightfield(fine_powder, strength=1.25, pad=1)

    sh_t = np.clip((ndotl_t - LIGHT_DIR[2]) * 1.55, -1.0, 1.0)
    thin_pure = np.where(
        sh_t[..., None] >= 0.0,
        thin_mid + (thin_lit - thin_mid) * sh_t[..., None],
        thin_mid + (thin_mid - thin_shd) * sh_t[..., None],
    )
    sh_tg = np.clip((ndotl_tg - LIGHT_DIR[2]) * 1.65, -1.0, 1.0)
    thin_pure += sh_tg[..., None] * (thin_lit - thin_shd) * 0.22

    mp_i = med_powder[1:-1, 1:-1]
    fp_i = fine_powder[1:-1, 1:-1]
    td_i = tonal[1:-1, 1:-1]
    br_i = broad[1:-1, 1:-1]
    wisp_cov = periodic_fbm(u_i * 0.9 + v_i * 0.3, v_i * 0.9 - u_i * 0.3, ((5, 0.45), (11, 0.35), (23, 0.20)), seed=501)
    # Multi-tile organic variation in spice powder density (wispy golden sand peeking through in thin spots, richer drifts in pockets!)
    dust_cov = np.clip(
        0.64 + (td_i - 0.5) * 0.42 + (wisp_cov - 0.5) * 0.34 + (mp_i - 0.5) * 0.26 + (px_grain2 - 0.5) * 0.26 + (px_grain - 0.5) * 0.30,
        0.24, 0.98,
    )
    thin_rgb = sand_macro_rgb * (1.0 - dust_cov[..., None]) + thin_pure * dust_cov[..., None]
    thin_rgb += ((br_i - 0.5) * 14.0 + (fp_i - 0.5) * 16.0 + (px_grain - 0.5) * 20.0 + (px_grain2 - 0.5) * 13.0)[..., None] * np.array([1.0, 0.85, 0.65], dtype=np.float32)
    spark_t = np.clip((px_grain3 - 0.86) / 0.14, 0.0, 1.0) * 40.0
    rich_fleck = np.clip((0.16 - px_grain3) / 0.16, 0.0, 1.0) * 0.40
    thin_rgb += spark_t[..., None] * glint_col
    thin_rgb = thin_rgb * (1.0 - rich_fleck[..., None]) + thin_shd * rich_fleck[..., None]

    # --- Thick Spice 4x4 Macro ---
    drift_u = u + (warp_a - 0.5) * 0.26
    drift_v = v + (warp_b - 0.5) * 0.26
    wind_drift = periodic_fbm(drift_u, drift_v, ((3, 0.42), (7, 0.36), (15, 0.22)), seed=505)
    h_thick = 0.34 * wind_drift + 0.38 * rip + 0.28 * fine_powder
    ndotl_k, _, _ = shade_heightfield(h_thick, strength=2.65, pad=1)
    ndotl_kg, _, _ = shade_heightfield(fine_powder, strength=1.55, pad=1)

    sh_k = np.clip((ndotl_k - LIGHT_DIR[2]) * 1.65, -1.0, 1.0)
    thick_rgb = np.where(
        sh_k[..., None] >= 0.0,
        thick_mid + (thick_lit - thick_mid) * sh_k[..., None],
        thick_mid + (thick_mid - thick_shd) * sh_k[..., None],
    )
    sh_kg = np.clip((ndotl_kg - LIGHT_DIR[2]) * 1.75, -1.0, 1.0)
    thick_rgb += sh_kg[..., None] * (thick_lit - thick_shd) * 0.24

    wd_i = wind_drift[1:-1, 1:-1]
    # Natural sweeping powdery wind-streaks & richer deep vermilion concentrated pockets
    dry_dust = np.clip((wd_i - 0.44) * 0.68 + (td_i - 0.5) * 0.30 + (px_grain2 - 0.5) * 0.26 + (px_grain - 0.5) * 0.20, 0.0, 0.48)
    deep_pocket = smoothstep(0.55, 0.90, 1.0 - wd_i) * smoothstep(0.35, 0.85, 1.0 - td_i) * 0.34
    thick_rgb = thick_rgb * (1.0 - dry_dust[..., None]) + thin_lit * dry_dust[..., None]
    thick_rgb = thick_rgb * (1.0 - deep_pocket[..., None]) + thick_shd * deep_pocket[..., None]

    thick_rgb += ((fp_i - 0.5) * 16.0 + (px_grain - 0.5) * 20.0 + (px_grain2 - 0.5) * 12.0)[..., None] * np.array([1.0, 0.80, 0.58], dtype=np.float32)
    spark_k = np.clip((px_grain3 - 0.85) / 0.15, 0.0, 1.0) * 46.0
    deep_fleck = np.clip((0.15 - px_grain3) / 0.15, 0.0, 1.0) * 0.32
    thick_rgb += spark_k[..., None] * glint_col
    thick_rgb = thick_rgb * (1.0 - deep_fleck[..., None]) + thick_shd * deep_fleck[..., None]

    return np.clip(thin_rgb, 0.0, 255.0).astype(np.float32), np.clip(thick_rgb, 0.0, 255.0).astype(np.float32)


def build_dunes_macro(sand_macro_rgb: np.ndarray) -> np.ndarray:
    """
    3x3 seamless macro-tile sheet (432x432 RGB) of sweeping, undulating,
    wind-carved Arrakis sand dunes!
    Strictly periodic over 432x432 with varied organic crescent barchan hills,
    curved wind-swept crests, and gentle sunlit desert troughs — ZERO parallel
    diagonal striping, ZERO 144px grid artifacts, and smooth transitions into
    TerrainTile_Dunes border tiles!
    """
    u, v = make_padded_uv(MACRO, pad=1)
    u_i = u[1:-1, 1:-1]
    v_i = v[1:-1, 1:-1]

    # Strong smooth organic domain warp spanning 1-3 tiles so dune crests curve in sweeping arcs
    warp_u = u + (periodic_fbm(u, v, ((1, 0.40), (2, 0.36), (4, 0.24)), seed=651) - 0.5) * 0.44
    warp_v = v + (periodic_fbm(u, v, ((1, 0.40), (2, 0.36), (4, 0.24)), seed=657) - 0.5) * 0.44

    # C-infinity smooth rolling Sahara barchan dune swells (softer crest curvature so
    # steep dark shadows never slice abruptly at macro-to-border tile junctions!)
    def smooth_crest(phase: np.ndarray, sharp: float = 0.24) -> np.ndarray:
        s = np.sin(phase)
        return np.clip(1.0 - np.sqrt(s * s + sharp * sharp), 0.0, 1.0)

    # Multi-directional sweeping crescent dunes (integer frequencies coprime to 4 -> 100% periodic 576x576!)
    crest_a = smooth_crest(math.pi * (3.0 * warp_u + 1.0 * warp_v + 0.18), sharp=0.24)
    crest_b = smooth_crest(math.pi * (1.0 * warp_u + 3.0 * warp_v - 0.36), sharp=0.25)
    crest_c = smooth_crest(math.pi * (3.0 * warp_u - 2.0 * warp_v + 0.62), sharp=0.26)

    # Organic wind-drift patch envelopes so each crest rises, curves into a crescent, and tapers smoothly
    env_a = smoothstep(0.16, 0.82, periodic_fbm(u, v, ((1, 0.45), (3, 0.35), (5, 0.20)), seed=661))
    env_b = smoothstep(0.20, 0.84, periodic_fbm(u, v, ((1, 0.40), (3, 0.38), (5, 0.22)), seed=663))
    env_c = smoothstep(0.26, 0.86, periodic_fbm(u, v, ((3, 0.55), (5, 0.45)), seed=665))

    def smax(a: np.ndarray, b: np.ndarray, k: float = 0.26) -> np.ndarray:
        h = np.clip(0.5 + 0.5 * (b - a) / k, 0.0, 1.0)
        return a * (1.0 - h) + b * h + k * h * (1.0 - h)

    r_ab = smax(crest_a * (0.34 + 0.66 * env_a), crest_b * (0.30 + 0.70 * env_b), k=0.26)
    r_all = smax(r_ab, crest_c * (0.22 + 0.64 * env_c), k=0.26)

    # Sweeping organic desert sand swells & barchan domes
    broad_swells = periodic_fbm(warp_u, warp_v, ((3, 0.44), (5, 0.34), (9, 0.22)), seed=671)
    barchan_swells = periodic_fbm(u, v, ((3, 0.45), (7, 0.35), (11, 0.20)), seed=673)

    dune_shape = 0.50 * np.power(np.clip(r_all, 0.0, 1.0), 1.25) + 0.30 * broad_swells + 0.20 * barchan_swells

    # Delicate wind-carved sand micro-ripples etched softly along dune flanks
    rip_ph = 2.0 * math.pi * (33.0 * u + 19.0 * v + (broad_swells - 0.5) * 3.0)
    slope_rip = (0.5 + 0.38 * np.sin(rip_ph) + 0.12 * np.sin(2.0 * rip_ph)) * 0.008

    h_pad = dune_shape + slope_rip
    ndotl, _, _ = shade_heightfield(h_pad, strength=8.4, pad=1)

    # Bright sunlit Arrakis dune palette calibrated to match TerrainTile_Dunes borders seamlessly
    crest_rgb = np.array([248.0, 221.0, 159.0], dtype=np.float32)
    slip_rgb = np.array([170.0, 127.0, 72.0], dtype=np.float32)

    light_delta = ndotl - LIGHT_DIR[2]
    lit = np.clip(light_delta * 1.95, 0.0, 1.0)
    shd = np.clip(-light_delta * 2.00, 0.0, 1.0)

    rgb = sand_macro_rgb.copy()
    rgb += np.array([2.5, 0.8, -2.5], dtype=np.float32)
    rgb = rgb * (1.0 - lit[..., None] * 0.62) + crest_rgb * (lit[..., None] * 0.62)
    rgb = rgb * (1.0 - shd[..., None] * 0.58) + slip_rgb * (shd[..., None] * 0.58)

    # Soft sunlit golden sand catchlight along curving dune crests
    spine = smoothstep(0.62, 0.84, r_all[1:-1, 1:-1]) * smoothstep(-0.04, 0.20, light_delta)
    rgb += spine[..., None] * np.array([18.0, 15.0, 9.0], dtype=np.float32)

    # Fine sparkling sand grain across both sunlit and shaded slip faces
    px_g = periodic_crisp_grain(u_i, v_i, MACRO, seed=683)
    fine_g = periodic_value_noise(u_i, v_i, 288, 288, seed=691, smooth=False)
    rgb += ((px_g - 0.5) * 14.0 + (fine_g - 0.5) * 10.0)[..., None] * np.array([1.0, 0.88, 0.70], dtype=np.float32)

    return np.clip(rgb, 0.0, 255.0).astype(np.float32)


def build_dunes_autotile(mask: int, sand_rgb: np.ndarray) -> np.ndarray:
    """
    Naturalized, 100% tile-periodic wind-sculpted Arrakis crescent dunes (0x14..0x23)!
    - Strictly integer-periodic frequencies (100% pixel-for-pixel seamless across
      adjacent border tiles!) and identical phase across all masks.
    - Matched wind-drifted ridge contrast right into the interior side so border tiles
      and terrain_dunes_macro.png merge continuously with zero rectangular box crease!
    """
    u, v = make_padded_uv(TILE, pad=1)
    u_i = u[1:-1, 1:-1]
    v_i = v[1:-1, 1:-1]
    sdf = autotile_sdf(u, v, mask, inset=0.085, corner_p=1.55)

    edge_n = periodic_fbm(u, v, ((2, 0.55), (4, 0.30), (8, 0.15)), seed=601) - 0.5
    # Organic sinuous outer sand-drift edge fading smoothly from flat desert sand
    envelope = smoothstep(-0.04, 0.36, sdf + edge_n * 0.13)

    # 100% tile-periodic curved dune waves (ONLY integer periods -> guaranteed 100% seamless!)
    warp_u = u + (periodic_fbm(u, v, ((2, 0.60), (4, 0.40)), seed=607) - 0.5) * 0.38
    warp_v = v + (periodic_fbm(u, v, ((2, 0.60), (4, 0.40)), seed=613) - 0.5) * 0.38

    def smooth_crest(phase: np.ndarray, sharp: float = 0.22) -> np.ndarray:
        s = np.sin(phase)
        return np.clip(1.0 - np.sqrt(s * s + sharp * sharp), 0.0, 1.0)

    # Broad sweeping curved swells + flowing wind-carved dune ridge at full interior strength
    swells = periodic_fbm(warp_u, warp_v, ((1, 0.40), (2, 0.38), (4, 0.22)), seed=619)
    arc_c = smooth_crest(math.pi * (1.0 * warp_u + 1.0 * warp_v - 0.22), sharp=0.22)
    arc_d = smooth_crest(math.pi * (1.0 * warp_u - 1.0 * warp_v + 0.34), sharp=0.24)
    sel_cd = smoothstep(0.24, 0.76, periodic_fbm(u, v, ((1, 0.55), (2, 0.45)), seed=623))
    crescent = arc_c * (1.0 - sel_cd) + arc_d * sel_cd

    # Strong natural wind-drifted ridge shading matching terrain_dunes_macro.png on the interior side!
    contour_drift = smoothstep(0.0, 0.42, sdf + edge_n * 0.13) * (0.60 + 0.40 * swells)
    dune_wave = 0.34 * contour_drift + 0.66 * np.power(np.clip(0.52 * crescent + 0.48 * swells, 0.0, 1.0), 1.25)

    # Delicate wind-carved sand micro-ripples (integer frequencies -> 100% periodic!)
    rip_phase = 2.0 * math.pi * (8.0 * u + 5.0 * v + (swells - 0.5) * 2.0)
    slope_rip = (0.5 + 0.38 * np.sin(rip_phase) + 0.12 * np.sin(2.0 * rip_phase)) * 0.008

    h_pad = envelope * (dune_wave + slope_rip)
    ndotl, _, _ = shade_heightfield(h_pad, strength=9.6, pad=1)

    crest_rgb = np.array([248.0, 221.0, 159.0], dtype=np.float32)
    slip_rgb = np.array([170.0, 127.0, 72.0], dtype=np.float32)

    light_delta = ndotl - LIGHT_DIR[2]
    lit = np.clip(light_delta * 2.05, 0.0, 1.0)
    shd = np.clip(-light_delta * 2.10, 0.0, 1.0)

    rgb = sand_rgb.copy()
    env_i = envelope[1:-1, 1:-1]
    rgb += env_i[..., None] * np.array([2.5, 0.8, -2.5], dtype=np.float32)
    rgb = rgb * (1.0 - lit[..., None] * 0.64) + crest_rgb * (lit[..., None] * 0.64)
    rgb = rgb * (1.0 - shd[..., None] * 0.60) + slip_rgb * (shd[..., None] * 0.60)

    spine = smoothstep(0.62, 0.84, crescent[1:-1, 1:-1]) * env_i * smoothstep(-0.04, 0.20, light_delta)
    rgb += spine[..., None] * np.array([18.0, 15.0, 9.0], dtype=np.float32)

    # Fine sparkling sand grain across both sunlit and shaded slip faces
    px_g = periodic_crisp_grain(u_i, v_i, TILE, seed=631)
    fine_g = periodic_value_noise(u_i, v_i, 72, 72, seed=641, smooth=False)
    rgb += (((px_g - 0.5) * 14.0 + (fine_g - 0.5) * 10.0) * env_i)[..., None] * np.array([1.0, 0.88, 0.70], dtype=np.float32)

    return np.clip(rgb, 0.0, 255.0).astype(np.float32)


def build_mesa_top_base() -> np.ndarray:
    """
    Flat elevated high-altitude weathered sandstone mesa plateau top (0x33 MountainFull),
    inspired directly by Razor / Mega Drive terrain.png (tile 0x33):
    Flat weathered fractured desert sandstone plateau with well-spaced, distinct
    3D-shaded sunlit desert boulders & outcrops (NOT cluttered gravel!), clearly
    elevated above the lower rock plateau. 100% tile-periodic at 144x144.
    """
    u, v = make_padded_uv(TILE, pad=1)
    u_i = u[1:-1, 1:-1]
    v_i = v[1:-1, 1:-1]

    broad = periodic_fbm(u, v, ((2, 0.52), (4, 0.48)), seed=711)
    meso = periodic_fbm(u, v, ((8, 0.42), (16, 0.34), (32, 0.24)), seed=719, smooth=False)
    fine = periodic_fbm(u, v, ((32, 0.45), (64, 0.35), (128, 0.20)), seed=727, smooth=False)

    # Flat weathered sandstone bedrock plates with crisp hairline fractures
    _, edge1, cell1, _, _ = periodic_voronoi_grid(u, v, side=5, seed=731, jitter=0.86)
    _, edge2, cell2, _, _ = periodic_voronoi_grid(u, v, side=11, seed=739, jitter=0.88)
    crack_gate = smoothstep(0.30, 0.74, periodic_fbm(u, v, ((4, 0.55), (8, 0.45)), seed=743))
    cracks = np.clip(
        (1.0 - smoothstep(0.0, 0.070, edge1)) * (0.45 + 0.55 * crack_gate)
        + (1.0 - smoothstep(0.0, 0.060, edge2)) * (0.35 + 0.65 * crack_gate) * 0.50,
        0.0, 1.0,
    )

    h_plat = 0.24 * broad + 0.26 * meso + 0.16 * cell1 + 0.10 * cell2 + 0.24 * fine - 0.18 * cracks
    ndotl_p, _, _ = shade_heightfield(h_plat, strength=3.4, pad=1)
    ndotl_f, _, _ = shade_heightfield(fine, strength=2.2, pad=1)

    # Warm elevated Arrakis mesa sandstone palette (matching Razor 0x33 weathered golden-umber rock)
    mid_rgb = np.array([138.0, 110.0, 74.0], dtype=np.float32)
    dark_rgb = np.array([92.0, 70.0, 44.0], dtype=np.float32)
    lit_rgb = np.array([182.0, 148.0, 100.0], dtype=np.float32)
    crev_rgb = np.array([60.0, 44.0, 26.0], dtype=np.float32)

    sh_p = np.clip((ndotl_p - LIGHT_DIR[2]) * 1.65, -1.0, 1.0)
    rgb = np.where(
        sh_p[..., None] >= 0.0,
        mid_rgb + (lit_rgb - mid_rgb) * sh_p[..., None],
        mid_rgb + (mid_rgb - dark_rgb) * sh_p[..., None],
    )
    rgb += np.clip((ndotl_f - LIGHT_DIR[2]) * 2.0, -1.0, 1.0)[..., None] * np.array([18.0, 15.0, 11.0], dtype=np.float32)

    b_i = broad[1:-1, 1:-1]
    c1_i = cell1[1:-1, 1:-1]
    cr_i = cracks[1:-1, 1:-1]
    rgb[..., 0] += (b_i - 0.5) * 7.0 + (c1_i - 0.5) * 9.0
    rgb[..., 1] += (b_i - 0.5) * 6.0 + (c1_i - 0.5) * 7.5
    rgb[..., 2] += (b_i - 0.5) * 4.5 + (c1_i - 0.5) * 5.5

    rgb = rgb * (1.0 - cr_i[..., None] * 0.46) + crev_rgb * (cr_i[..., None] * 0.46)

    # Distinct, well-spaced Razor mesa-top sunlit weathered boulders & rocks (~18% coverage,
    # leaving flat fractured sandstone plateau clearly visible like Razor tile 0x33!)
    for side, seed_b, keep_thresh, rad_base, rad_var, strength_b in [
        (5, 751, 0.72, 0.21, 0.11, 0.90),
        (11, 761, 0.78, 0.19, 0.11, 0.76),
    ]:
        f1_b, edge_b, val_b, vx_b, vy_b = periodic_voronoi_grid(u_i, v_i, side=side, seed=seed_b, jitter=0.86)
        # Angular rocky boulder silhouette modulated slightly by fine rock noise
        ang_mod = (fine[1:-1, 1:-1] - 0.5) * 0.07
        b_rad = rad_base + rad_var * ((val_b * 13.37) % 1.0)
        b_keep = (val_b > keep_thresh).astype(np.float32)
        b_core = (1.0 - smoothstep(b_rad * 0.65, b_rad * 1.02, f1_b + ang_mod)) * smoothstep(0.01, 0.10, edge_b) * b_keep

        # Crisp SE drop shadow cast by each sunlit boulder onto the flat plateau
        sh_shift = 4 if side == 5 else 2
        b_shd = np.roll(np.roll(b_core, sh_shift, axis=0), sh_shift, axis=1) * (1.0 - b_core)
        rgb *= (1.0 - b_shd[..., None] * 0.46)

        # Crisp 3D weathered sandstone boulder lighting (pale-gold sunlit NW top, dark SE base)
        b_dir = np.clip((vx_b * LIGHT_DIR[0] + vy_b * LIGHT_DIR[1]) / np.maximum(b_rad, 1e-4) * 1.50, -1.0, 1.0)
        b_top = np.array([224.0, 196.0, 140.0], dtype=np.float32)
        b_mid = np.array([158.0, 126.0, 82.0], dtype=np.float32)
        b_dark = np.array([72.0, 52.0, 32.0], dtype=np.float32)
        b_col = np.where(
            b_dir[..., None] >= 0.0,
            b_mid + (b_top - b_mid) * b_dir[..., None],
            b_mid + (b_dark - b_mid) * (-b_dir[..., None]),
        )
        rgb = rgb * (1.0 - b_core[..., None] * strength_b) + b_col * (b_core[..., None] * strength_b)

    # Crisp 1-2px sandstone mineral grit
    px_g1 = periodic_crisp_grain(u_i, v_i, TILE, seed=769)
    px_g2 = periodic_crisp_grain(u_i, v_i, TILE // 2, seed=773)
    rgb += ((px_g1 - 0.5) * 16.0 + (px_g2 - 0.5) * 10.0)[..., None] * np.array([1.0, 0.90, 0.76], dtype=np.float32)

    return np.clip(rgb, 0.0, 255.0).astype(np.float32)


def build_mesa_top_macro() -> np.ndarray:
    """
    3x3 seamless macro-tile sheet (432x432 RGB) of flat weathered Arrakis
    Razor sandstone mesa plateau top!
    Strictly periodic over 432x432 using coprime frequencies (1, 2, 4, 5, 7, 11)
    and coprime Voronoi grids (14, 31) so large mesas NEVER repeat 1x1 boulders.
    Matches exact mean RGB & palette of build_mesa_top_base().
    """
    u, v = make_padded_uv(MACRO, pad=1)
    u_i = u[1:-1, 1:-1]
    v_i = v[1:-1, 1:-1]

    broad = periodic_fbm(u, v, ((1, 0.40), (3, 0.36), (7, 0.24)), seed=713)
    tonal_drift = periodic_fbm(u, v, ((2, 0.50), (5, 0.50)), seed=715)
    meso = periodic_fbm(u, v, ((15, 0.40), (30, 0.35), (60, 0.25)), seed=721, smooth=False)
    fine = periodic_fbm(u, v, ((128, 0.45), (256, 0.35), (512, 0.20)), seed=729, smooth=False)

    # Coprime weathered sandstone bedrock plates with crisp hairline fractures
    _, edge1, cell1, _, _ = periodic_voronoi_grid(u, v, side=19, seed=733, jitter=0.86)
    _, edge2, cell2, _, _ = periodic_voronoi_grid(u, v, side=41, seed=741, jitter=0.88)
    crack_gate = smoothstep(0.28, 0.74, periodic_fbm(u, v, ((3, 0.45), (5, 0.35), (9, 0.20)), seed=745))
    cracks = np.clip(
        (1.0 - smoothstep(0.0, 0.070, edge1)) * (0.45 + 0.55 * crack_gate)
        + (1.0 - smoothstep(0.0, 0.060, edge2)) * (0.35 + 0.65 * crack_gate) * 0.50,
        0.0, 1.0,
    )

    h_plat = 0.24 * broad + 0.26 * meso + 0.16 * cell1 + 0.10 * cell2 + 0.24 * fine - 0.18 * cracks
    ndotl_p, _, _ = shade_heightfield(h_plat, strength=3.4, pad=1)
    ndotl_f, _, _ = shade_heightfield(fine, strength=2.2, pad=1)

    mid_rgb = np.array([138.0, 110.0, 74.0], dtype=np.float32)
    dark_rgb = np.array([92.0, 70.0, 44.0], dtype=np.float32)
    lit_rgb = np.array([182.0, 148.0, 100.0], dtype=np.float32)
    crev_rgb = np.array([60.0, 44.0, 26.0], dtype=np.float32)

    sh_p = np.clip((ndotl_p - LIGHT_DIR[2]) * 1.65, -1.0, 1.0)
    rgb = np.where(
        sh_p[..., None] >= 0.0,
        mid_rgb + (lit_rgb - mid_rgb) * sh_p[..., None],
        mid_rgb + (mid_rgb - dark_rgb) * sh_p[..., None],
    )
    rgb += np.clip((ndotl_f - LIGHT_DIR[2]) * 2.0, -1.0, 1.0)[..., None] * np.array([18.0, 15.0, 11.0], dtype=np.float32)

    b_i = broad[1:-1, 1:-1]
    td_i = tonal_drift[1:-1, 1:-1]
    c1_i = cell1[1:-1, 1:-1]
    cr_i = cracks[1:-1, 1:-1]
    rgb[..., 0] += (td_i - 0.5) * 14.0 + (b_i - 0.5) * 9.0 + (c1_i - 0.5) * 11.0
    rgb[..., 1] += (td_i - 0.5) * 11.5 + (b_i - 0.5) * 7.5 + (c1_i - 0.5) * 9.0
    rgb[..., 2] += (td_i - 0.5) * 8.0 + (b_i - 0.5) * 5.5 + (c1_i - 0.5) * 6.5

    rgb = rgb * (1.0 - cr_i[..., None] * 0.46) + crev_rgb * (cr_i[..., None] * 0.46)

    # Multi-tile varied boulder clusters (coprime Voronoi grids 19 and 41 + macro cluster envelope!)
    boulder_env = smoothstep(0.26, 0.80, periodic_fbm(u_i, v_i, ((3, 0.50), (5, 0.35), (9, 0.15)), seed=753))
    for side, seed_b, keep_base, rad_base, rad_var, strength_b, sh_shift in [
        (19, 755, 0.76, 0.21, 0.11, 0.90, 4),
        (41, 763, 0.81, 0.19, 0.11, 0.76, 2),
    ]:
        f1_b, edge_b, val_b, vx_b, vy_b = periodic_voronoi_grid(u_i, v_i, side=side, seed=seed_b, jitter=0.86)
        ang_mod = (fine[1:-1, 1:-1] - 0.5) * 0.07
        b_rad = rad_base + rad_var * ((val_b * 13.37) % 1.0)
        b_keep = (val_b > (keep_base - 0.09 * boulder_env)).astype(np.float32)
        b_core = (1.0 - smoothstep(b_rad * 0.65, b_rad * 1.02, f1_b + ang_mod)) * smoothstep(0.01, 0.10, edge_b) * b_keep

        b_shd = np.roll(np.roll(b_core, sh_shift, axis=0), sh_shift, axis=1) * (1.0 - b_core)
        rgb *= (1.0 - b_shd[..., None] * 0.46)

        b_dir = np.clip((vx_b * LIGHT_DIR[0] + vy_b * LIGHT_DIR[1]) / np.maximum(b_rad, 1e-4) * 1.50, -1.0, 1.0)
        b_top = np.array([224.0, 196.0, 140.0], dtype=np.float32)
        b_mid = np.array([158.0, 126.0, 82.0], dtype=np.float32)
        b_dark = np.array([72.0, 52.0, 32.0], dtype=np.float32)
        b_col = np.where(
            b_dir[..., None] >= 0.0,
            b_mid + (b_top - b_mid) * b_dir[..., None],
            b_mid + (b_dark - b_mid) * (-b_dir[..., None]),
        )
        rgb = rgb * (1.0 - b_core[..., None] * strength_b) + b_col * (b_core[..., None] * strength_b)

    px_g1 = periodic_crisp_grain(u_i, v_i, MACRO, seed=771)
    px_g2 = periodic_crisp_grain(u_i, v_i, MACRO // 2, seed=775)
    rgb += ((px_g1 - 0.5) * 16.0 + (px_g2 - 0.5) * 10.0)[..., None] * np.array([1.0, 0.90, 0.76], dtype=np.float32)

    return np.clip(rgb, 0.0, 255.0).astype(np.float32)


def build_mountain_alpha_tile(
    mask: int,
    mesa_top_rgb: np.ndarray,
) -> Tuple[np.ndarray, np.ndarray]:
    """
    True-HD 144x144 RGBA Razor Terraced Sandstone Mesa Cliffs (mask 0..15):
    - Mask 15: opaque mesa_top_rgb (alpha = 255)
    - Masks 0..14: crisp Razor cliff walls + flat mesa top with background outside
      the cliff foot 100% transparent (alpha = 0), so mountains sitting directly on
      Sand NEVER show jagged gray rock corners sticking out into the desert!
    - Smooth diagonal corner geometry (inset=0.055, corner_p=1.28) — NO pinched half-circles!
    - Warm cast shadow (RGB 42,28,16) + sandstone talus strictly fade to alpha=0 by 0.032
      from every exposed tile border!
    """
    if mask == 0x0F:
        return mesa_top_rgb.copy(), np.ones((TILE, TILE), dtype=np.float32)

    pad = 2
    u, v = make_padded_uv(TILE, pad=pad)
    u_i = u[pad:-pad, pad:-pad]
    v_i = v[pad:-pad, pad:-pad]

    inset = 0.064 if mask == 0 else 0.074
    sdf = autotile_sdf(
        u, v, mask,
        inset=inset,
        corner_p=1.38,
        p_cap=1.52,
        p_island=1.60,
        cap_start=0.43,
    )

    # Smooth outward downhill cliff direction from SDF gradient
    gx = (sdf[pad:-pad, pad + 1 : sdf.shape[1] - pad + 1] - sdf[pad:-pad, pad - 1 : sdf.shape[1] - pad - 1])
    gy = (sdf[pad + 1 : sdf.shape[0] - pad + 1, pad:-pad] - sdf[pad - 1 : sdf.shape[0] - pad - 1, pad:-pad])
    g_len = np.sqrt(gx * gx + gy * gy) + 1e-6
    out_x = (-gx / g_len).astype(np.float32)
    out_y = (-gy / g_len).astype(np.float32)

    # Sun from NW (-0.7071, -0.7071): +1 on NW sunlit slopes, -1 on SE dramatic dark cliff walls!
    sun_facing = (-(out_x + out_y) * 0.70710678).astype(np.float32)

    shadow_side = smoothstep(0.24, -0.28, sun_facing)
    lit_side = 1.0 - shadow_side
    ramp_w_i = (0.19 + 0.11 * shadow_side).astype(np.float32)
    if mask == 0:
        ramp_w_i = (0.16 + 0.11 * shadow_side).astype(np.float32)

    # Craggy geological perimeter & rim with breathing room inside exposed borders
    # so the sunlit North/West cliff foot undulates organically with ZERO straight horizontal clipping!
    exp_d = exposed_edge_distance(u, v, mask)
    crag_env = smoothstep(0.015, 0.058, exp_d)
    crag_ridge = (periodic_ridged(u, v, ((4, 0.50), (8, 0.30), (16, 0.20)), seed=703, power=1.7) - 0.50) * 0.060
    crag_macro = (periodic_fbm(u, v, ((3, 0.45), (6, 0.35), (12, 0.20)), seed=701) - 0.50) * 0.090
    crag_micro = (periodic_fbm(u, v, ((24, 0.55), (48, 0.45)), seed=709, smooth=False) - 0.50) * 0.020
    sdf_p = sdf + (crag_macro + crag_ridge + crag_micro) * crag_env
    sdf_pi = sdf_p[pad:-pad, pad:-pad]

    rim_jagged = (periodic_ridged(u_i, v_i, ((8, 0.50), (16, 0.32), (32, 0.18)), seed=705, power=1.9) - 0.5) * 0.048

    t_cliff = np.clip((sdf_pi + rim_jagged * smoothstep(0.45, 0.90, np.clip(sdf_pi / ramp_w_i, 0.0, 1.0))) / ramp_w_i, 0.0, 1.0)
    ramp_w_pad = np.pad(ramp_w_i, pad, mode="edge")
    t_pad = np.clip(sdf_p / ramp_w_pad, 0.0, 1.0)

    # Stepped sedimentary sandstone strata ledges along the cliff wall
    terrace_wobble = (periodic_fbm(u, v, ((6, 0.55), (12, 0.45)), seed=781) - 0.5) * 0.18
    strata_phase = (t_pad + terrace_wobble) * 3.0 * math.pi
    strata_step = np.sin(strata_phase) * 0.048 * (t_pad * (1.0 - t_pad) * 4.0)

    # Downhill-aligned LIC rock striations & fissure chutes
    rib_acc = np.zeros_like(u_i, dtype=np.float32)
    fissure_acc = np.zeros_like(u_i, dtype=np.float32)
    step_lic = 0.010
    for k in (-2, -1, 0, 1, 2):
        su = u_i + out_x * (k * step_lic)
        sv = v_i + out_y * (k * step_lic)
        rib_acc += periodic_ridged(su, sv, ((12, 0.45), (24, 0.35), (48, 0.20)), seed=787, power=1.8)
        fissure_acc += periodic_ridged(su, sv, ((18, 0.55), (36, 0.45)), seed=797, power=2.5)
    rib_lic = rib_acc / 5.0
    fissure_lic = fissure_acc / 5.0

    # Carved angular rocky cliff facets
    crag_face = periodic_ridged(u, v, ((14, 0.48), (28, 0.32), (56, 0.20)), seed=801, power=1.9)
    slope_band_pad = smoothstep(0.0, 0.12, t_pad) * (1.0 - smoothstep(0.88, 1.0, t_pad))
    h_cliff_pad = np.clip(t_pad + strata_step + (crag_face - 0.5) * 0.18 * slope_band_pad, 0.0, 1.0)
    ndotl_c, _, _ = shade_heightfield(h_cliff_pad, strength=14.5, pad=pad)
    facet_d = np.clip((ndotl_c - LIGHT_DIR[2]) * 1.55, -1.0, 1.0)

    # Strict exposed border guard so mesa foot never touches an exposed tile border
    cliff_edge_guard = exposed_border_fade(u_i, v_i, mask, zero_margin=0.014, full_margin=0.036)
    in_mesa = smoothstep(0.02, 0.14, t_cliff) * cliff_edge_guard
    on_top = smoothstep(0.89, 0.98, t_cliff)
    on_slope = in_mesa * (1.0 - on_top)
    strata_shelf_i = smoothstep(0.54, 0.92, np.cos(strata_phase[pad:-pad, pad:-pad]))
    fiss_cut = smoothstep(0.60, 0.88, fissure_lic)

    # --- 1) Dramatic Dark-Shadowed Carved Cliff Wall (South & East faces) ---
    dark_crev = np.array([20.0, 13.0, 10.0], dtype=np.float32)
    dark_wall = np.array([46.0, 29.0, 19.0], dtype=np.float32)
    dark_buttress = np.array([108.0, 74.0, 46.0], dtype=np.float32)

    overhang_ao = smoothstep(0.28, 0.86, t_cliff)
    buttress_hi = smoothstep(0.36, 0.84, rib_lic) * (0.45 + 0.55 * np.clip(0.5 + facet_d, 0.0, 1.0)) * (1.0 - 0.38 * overhang_ao)

    shd_wall_rgb = dark_wall * (1.0 - 0.50 * overhang_ao[..., None]) + dark_crev * (0.50 * overhang_ao[..., None])
    shd_wall_rgb = shd_wall_rgb * (1.0 - buttress_hi[..., None] * 0.62) + dark_buttress * (buttress_hi[..., None] * 0.62)
    shd_wall_rgb = shd_wall_rgb * (1.0 - fiss_cut[..., None] * 0.60) + dark_crev * (fiss_cut[..., None] * 0.60)
    shd_wall_rgb += (strata_shelf_i * (1.0 - overhang_ao * 0.45))[..., None] * np.array([22.0, 15.0, 9.0], dtype=np.float32)
    shd_wall_rgb += facet_d[..., None] * np.array([16.0, 11.0, 7.0], dtype=np.float32)

    # --- 2) Warm Sunlit Weathered Sandstone Escarpment Slope (North & West) ---
    lit_chute = np.array([86.0, 62.0, 36.0], dtype=np.float32)
    lit_slope = np.array([164.0, 132.0, 82.0], dtype=np.float32)
    lit_rib = np.array([214.0, 182.0, 124.0], dtype=np.float32)

    rib_hi_l = smoothstep(0.32, 0.82, rib_lic)
    lit_wall_rgb = lit_chute + (lit_slope - lit_chute) * smoothstep(0.14, 0.68, rib_lic)[..., None]
    lit_wall_rgb = lit_wall_rgb * (1.0 - rib_hi_l[..., None] * 0.54) + lit_rib * (rib_hi_l[..., None] * 0.54)
    lit_wall_rgb = lit_wall_rgb * (1.0 - fiss_cut[..., None] * 0.50) + lit_chute * (fiss_cut[..., None] * 0.50)
    lit_wall_rgb += strata_shelf_i[..., None] * np.array([26.0, 21.0, 13.0], dtype=np.float32)
    lit_wall_rgb += facet_d[..., None] * np.array([26.0, 21.0, 14.0], dtype=np.float32)

    cliff_wall_rgb = lit_wall_rgb * lit_side[..., None] + shd_wall_rgb * shadow_side[..., None]

    # --- 3) Thin, Sharp, Jagged Sunlit Pale-Gold Sandstone Crest Rim ---
    rim_band = smoothstep(0.81, 0.90, t_cliff) * (1.0 - smoothstep(0.92, 0.985, t_cliff))
    rim_crag = np.clip(0.55 + 0.55 * rib_lic - 0.35 * fiss_cut, 0.18, 1.0)
    rim_strength = np.clip(rim_band * rim_crag * 1.12, 0.0, 1.0)
    rim_col_lit = np.array([242.0, 218.0, 158.0], dtype=np.float32)
    rim_col_shd = np.array([228.0, 196.0, 132.0], dtype=np.float32)
    rim_col = rim_col_lit * lit_side[..., None] + rim_col_shd * shadow_side[..., None]

    # Mesa surface color (cliff wall -> flat mesa top -> crisp sunlit crest rim)
    mesa_rgb = cliff_wall_rgb * (1.0 - on_top[..., None]) + mesa_top_rgb * on_top[..., None]
    mesa_rgb = mesa_rgb * (1.0 - rim_strength[..., None] * 0.88) + rim_col * (rim_strength[..., None] * 0.88)

    # Sharp dark undercut directly beneath the crest lip on SE faces
    under_rim = smoothstep(0.68, 0.82, t_cliff) * (1.0 - smoothstep(0.82, 0.89, t_cliff)) * shadow_side
    mesa_rgb = mesa_rgb * (1.0 - under_rim[..., None] * 0.58) + np.array([16.0, 10.0, 8.0], dtype=np.float32) * (under_rim[..., None] * 0.58)

    # Crisp 1-2px fractured rock mineral grain across cliff face
    px_g = periodic_crisp_grain(u_i, v_i, TILE, seed=733)
    mesa_rgb += ((px_g - 0.5) * 17.0 * on_slope)[..., None] * np.array([1.0, 0.90, 0.76], dtype=np.float32)
    mesa_rgb = np.clip(mesa_rgb, 0.0, 255.0)

    # Soft warm cast shadow onto ground below along cliff foot (fades cleanly to 0 by 0.030!)
    fade_e = exposed_border_fade(u_i, v_i, mask, zero_margin=0.030, full_margin=0.085)
    base_shd_alpha = smoothstep(-0.072, 0.025, sdf_pi) * (1.0 - in_mesa) * (0.18 + 0.82 * shadow_side) * fade_e * 0.40
    shd_rgb = np.array([42.0, 28.0, 16.0], dtype=np.float32)

    # Layer 1: warm cast shadow
    a_cur = base_shd_alpha
    rgb_cur = np.broadcast_to(shd_rgb, (TILE, TILE, 3)).copy()

    # Layer 2: opaque terraced mesa cliff + plateau OVER cast shadow
    a_next = in_mesa + a_cur * (1.0 - in_mesa)
    rgb_cur = (
        mesa_rgb * in_mesa[..., None] + rgb_cur * (a_cur * (1.0 - in_mesa))[..., None]
    ) / np.maximum(a_next[..., None], 1e-5)
    a_cur = a_next

    # Layer 3: scattered sandstone talus boulders along cliff foot (pure mesa sandstone tone,
    # strictly inside fade_e so ZERO jagged gray pixels stick out into adjacent sand!)
    f1_t, _, val_t, vx_t, vy_t = periodic_voronoi_grid(u_i, v_i, side=20, seed=811, jitter=0.90)
    foot_band = smoothstep(-0.038, 0.020, sdf_pi) * (1.0 - smoothstep(0.035, 0.115, sdf_pi)) * fade_e
    t_rad = 0.20 + 0.12 * ((val_t * 17.3) % 1.0)
    t_keep = (val_t > 0.62).astype(np.float32) * foot_band
    t_core = (1.0 - smoothstep(t_rad * 0.52, t_rad, f1_t)) * t_keep
    t_ndotl = np.clip((vx_t * LIGHT_DIR[0] + vy_t * LIGHT_DIR[1]) / np.maximum(t_rad, 1e-4) * 1.4, -1.0, 1.0)
    t_col = np.clip(
        np.array([142.0, 114.0, 78.0], dtype=np.float32)
        + t_ndotl[..., None] * np.array([46.0, 38.0, 26.0], dtype=np.float32),
        0.0, 255.0,
    )
    a_tal = t_core * 0.88

    a_next = a_tal + a_cur * (1.0 - a_tal)
    rgb_cur = (
        t_col * a_tal[..., None] + rgb_cur * (a_cur * (1.0 - a_tal))[..., None]
    ) / np.maximum(a_next[..., None], 1e-5)
    a_cur = a_next

    return np.clip(rgb_cur, 0.0, 255.0).astype(np.float32), np.clip(a_cur, 0.0, 1.0).astype(np.float32)


def build_mountain_alpha_sheet(mesa_top_rgb: np.ndarray) -> Image.Image:
    """
    16x1 RGBA32 sprite strip (2304x144):
      Cells 0..14 : Razor terraced sandstone mesa cliffs with transparent ground outside
      Cell  15    : Opaque mesa_top_rgb (alpha = 255)
    """
    sheet = np.zeros((TILE, 16 * TILE, 4), dtype=np.uint8)
    for m in range(16):
        rgb, alpha = build_mountain_alpha_tile(m, mesa_top_rgb)
        sheet[:, m * TILE : (m + 1) * TILE] = to_uint8_rgba(rgb, alpha * 255.0)
    return Image.fromarray(sheet, mode="RGBA")


def build_mountain_autotile(
    mask: int,
    rock_rgb: np.ndarray,
    mesa_top_rgb: np.ndarray,
) -> np.ndarray:
    """
    Fallback RGB Razor mountain autotile for terrain.png: composites the exact same
    terrain_mountain_alpha tile over rock_rgb so fallback rendering matches 100%.
    """
    if mask == 0x0F:
        return mesa_top_rgb.copy()
    fg_rgb, fg_a = build_mountain_alpha_tile(mask, mesa_top_rgb)
    rgb = rock_rgb * (1.0 - fg_a[..., None]) + fg_rgb * fg_a[..., None]
    return np.clip(rgb, 0.0, 255.0).astype(np.float32)


def build_spice_autotile(
    mask: int,
    bg_rgb: np.ndarray,
    fg_rgb: np.ndarray,
    is_thick: bool = False,
) -> np.ndarray:
    """
    Authentic dry powdery Dune II / Razor spice transition blending over sand (thin)
    or thin spice (thick). Uses crisp feathery wind-blown dry powder scatter along
    the border — ZERO raised muddy rims or dark outlines!
    """
    if mask == 0x0F:
        return fg_rgb.copy()

    u, v = make_padded_uv(TILE, pad=1)
    u_i = u[1:-1, 1:-1]
    v_i = v[1:-1, 1:-1]
    sdf = autotile_sdf(u, v, mask, inset=0.140 if is_thick else 0.150, corner_p=1.50)

    # Organic wind-drifted powder border (slightly wind-streaked NW-SE!)
    drift_n = periodic_fbm(u, v, ((3, 0.45), (6, 0.30), (12, 0.25)), seed=809 if not is_thick else 827) - 0.5
    wisp_n = periodic_fbm(u * 0.85 + v * 0.35, v * 0.85 - u * 0.35, ((6, 0.50), (12, 0.30), (24, 0.20)), seed=821 if not is_thick else 839) - 0.5

    sdf_p = sdf + drift_n * 0.145 + wisp_n * 0.065
    # Wider feathery dry powder transition so orange spice dust scatters organically across desert sand!
    alpha = smoothstep(-0.095, 0.115, sdf_p[1:-1, 1:-1])

    # Crisp high-frequency dry powdery stipple scatter (1-2px grains drifting into sand!)
    px_stipple = periodic_crisp_grain(u_i, v_i, TILE, seed=853 if not is_thick else 857)
    px_stipple2 = periodic_crisp_grain(u_i, v_i, TILE // 2, seed=859 if not is_thick else 861)
    fine_stipple = periodic_value_noise(u_i, v_i, 72, 72, seed=863 if not is_thick else 877, smooth=False)

    edge_band = alpha * (1.0 - alpha) * 4.0
    scatter = (0.46 * px_stipple + 0.30 * px_stipple2 + 0.24 * fine_stipple) - 0.5
    alpha_g = np.clip(alpha + scatter * 0.96 * edge_band, 0.0, 1.0)
    alpha_g = smoothstep(0.10, 0.90, alpha_g)

    # Flat dry powder blend — ZERO raised wet rim shading!
    rgb = bg_rgb * (1.0 - alpha_g[..., None]) + fg_rgb * alpha_g[..., None]

    return np.clip(rgb, 0.0, 255.0).astype(np.float32)


def build_spice_bloom(
    sand_rgb: np.ndarray,
    palette: Dict[str, Tuple[float, float, float]],
    special: bool = False,
) -> np.ndarray:
    """
    Ultra-detailed 144x144 cracked crusted desert spice mound (0x54) or mineral
    opal-sandstone vent for Special Bloom (0x55), seamlessly surrounded by sand_base.
    """
    u, v = make_padded_uv(TILE, pad=1)
    u_i = u[1:-1, 1:-1]
    v_i = v[1:-1, 1:-1]
    dx = u - 0.5
    dy = v - 0.5
    r = np.sqrt(dx * dx + dy * dy)
    ang = np.arctan2(dy, dx)

    lobe = periodic_fbm(u, v, ((4, 0.50), (8, 0.30), (16, 0.20)), seed=907 if not special else 919) - 0.5
    fine = periodic_fbm(u, v, ((24, 0.50), (48, 0.30), (96, 0.20)), seed=929 if not special else 937, smooth=False)
    r_mod = r + lobe * 0.068

    outer_dome = smoothstep(0.45, 0.17, r_mod)
    vent_dip = smoothstep(0.24, 0.04, r_mod) * 0.58
    h_pad = np.clip(outer_dome - vent_dip + (fine - 0.5) * 0.10 * outer_dome, 0.0, 1.0)

    ndotl, _, _ = shade_heightfield(h_pad, strength=13.5, pad=1)
    r_i = r[1:-1, 1:-1]
    rm_i = r_mod[1:-1, 1:-1]
    ang_i = ang[1:-1, 1:-1]
    lobe_i = lobe[1:-1, 1:-1]
    fine_i = fine[1:-1, 1:-1]
    px_g = periodic_crisp_grain(u_i, v_i, TILE, seed=941 if not special else 947)

    rgb = sand_rgb.copy()

    # Sculpted sunlit NW / shaded SE crusted desert blister mound
    light_delta = ndotl - LIGHT_DIR[2]
    dome_mask = smoothstep(0.47, 0.23, rm_i)
    rgb += (np.clip(light_delta * 2.2, 0.0, 1.0) * dome_mask)[..., None] * np.array([44.0, 36.0, 24.0], dtype=np.float32)
    rgb -= (np.clip(-light_delta * 2.3, 0.0, 1.0) * dome_mask)[..., None] * np.array([66.0, 50.0, 32.0], dtype=np.float32)

    # Cracked crust plates across dome surface
    _, plate_e, _, _, _ = periodic_voronoi_grid(u_i, v_i, side=9, seed=953 if not special else 967, jitter=0.88)
    plate_crk = (1.0 - smoothstep(0.0, 0.075, plate_e)) * smoothstep(0.40, 0.16, rm_i)

    # Sharp radiating pressure fissures opening across the swollen crown
    num_cracks = 5 if not special else 6
    crack_wave = np.abs(np.sin(ang_i * (num_cracks * 0.5) + lobe_i * 5.2 + (fine_i - 0.5) * 0.8))
    fissures = (1.0 - smoothstep(0.0, 0.20, crack_wave)) * smoothstep(0.37, 0.10, rm_i)
    core_vent = smoothstep(0.21, 0.07, rm_i)
    open_mask = np.clip(core_vent + fissures * 0.88 + plate_crk * 0.35, 0.0, 1.0)

    crust_rim = smoothstep(0.34, 0.18, rm_i) * (1.0 - open_mask) * 0.36
    rgb = rgb * (1.0 - crust_rim[..., None]) + np.array([112.0, 78.0, 42.0], dtype=np.float32) * crust_rim[..., None]

    if not special:
        glow_col = np.array(palette["bloom_glow"], dtype=np.float32)
        deep_col = np.array(palette["thick_mid"], dtype=np.float32)
        thin_col = np.array(palette["thin_mid"], dtype=np.float32)
        glint_col = np.array(palette["glint"], dtype=np.float32)

        inner_core = smoothstep(0.15, 0.03, rm_i)
        fissure_col = deep_col * (1.0 - inner_core[..., None]) + glow_col * inner_core[..., None]
        fissure_col += ((px_g - 0.5) * 28.0)[..., None]
        fissure_col += np.clip((px_g - 0.85) / 0.15, 0.0, 1.0)[..., None] * 48.0 * glint_col
        pit = smoothstep(0.06, 0.01, r_i) * 0.28
        fissure_col *= (1.0 - pit[..., None])

        rgb = rgb * (1.0 - open_mask[..., None]) + fissure_col * open_mask[..., None]
        # Crisp granular spice powder scattered around the mound skirt
        dust_halo = smoothstep(0.43, 0.18, rm_i) * (1.0 - open_mask) * smoothstep(0.25, 0.85, 0.55 * fine_i + 0.45 * px_g) * 0.42
        rgb = rgb * (1.0 - dust_halo[..., None]) + thin_col * dust_halo[..., None]
    else:
        rim_col = np.array([158.0, 132.0, 86.0], dtype=np.float32)
        core_col = np.array([118.0, 190.0, 180.0], dtype=np.float32)
        bright_core = np.array([226.0, 244.0, 228.0], dtype=np.float32)
        inner_core = smoothstep(0.13, 0.03, rm_i)
        fissure_col = rim_col * 0.36 + core_col * 0.64
        fissure_col = fissure_col * (1.0 - inner_core[..., None]) + bright_core * inner_core[..., None]
        fissure_col += ((px_g - 0.5) * 24.0)[..., None]
        rgb = rgb * (1.0 - open_mask[..., None]) + fissure_col * open_mask[..., None]

    return np.clip(rgb, 0.0, 255.0).astype(np.float32)


# ---------------------------------------------------------------------------
# Full 11x8 Terrain Sheet Assembly (1584x1152 RGB)
# ---------------------------------------------------------------------------

def build_terrain_sheet(
    sand_rgb: np.ndarray,
    rock_rgb: np.ndarray,
    slab_half: np.ndarray,
    slab_dest: np.ndarray,
    slab_clean: np.ndarray,
    rock_tiles: list[np.ndarray],
    dune_tiles: list[np.ndarray],
    mtn_tiles: list[np.ndarray],
    special_bloom: np.ndarray,
    spice_variant: str,
) -> Image.Image:
    palette = SPICE_PALETTES[spice_variant]
    thin_spice_base, thick_spice_base = build_spice_surfaces(palette, sand_rgb)

    sheet = np.zeros((ROWS * TILE, COLS * TILE, 3), dtype=np.uint8)

    def place(idx: int, rgb: np.ndarray) -> None:
        col = idx % COLS
        row = idx // COLS
        sheet[row * TILE : (row + 1) * TILE, col * TILE : (col + 1) * TILE] = to_uint8_rgb(rgb)

    place(0x00, slab_half)
    place(0x01, slab_dest)
    place(0x02, slab_clean)
    place(0x03, sand_rgb)

    for m in range(16):
        place(0x04 + m, rock_tiles[m])
        place(0x14 + m, dune_tiles[m])
        place(0x24 + m, mtn_tiles[m])
        place(0x34 + m, build_spice_autotile(m, sand_rgb, thin_spice_base, is_thick=False))
        place(0x44 + m, build_spice_autotile(m, thin_spice_base, thick_spice_base, is_thick=True))

    place(0x54, build_spice_bloom(sand_rgb, palette, special=False))
    place(0x55, special_bloom)
    place(0x56, sand_rgb)
    place(0x57, sand_rgb)

    return Image.fromarray(sheet, mode="RGB")


# ---------------------------------------------------------------------------
# Craters: rock_damage.png & sand_damage.png (864x144 each)
# ---------------------------------------------------------------------------

def _make_crater_tile(
    radius: float,
    seed: int,
    on_rock: bool,
) -> np.ndarray:
    """Single 144x144 RGBA 3D-lit crater with shattered rock fragments, radial fractures, and crisp berms."""
    u, v = make_padded_uv(TILE, pad=1)
    u_i = u[1:-1, 1:-1]
    v_i = v[1:-1, 1:-1]
    rng = np.random.default_rng(seed)

    def single_bowl(cx: float, cy: float, rad: float, s: int) -> Tuple[np.ndarray, np.ndarray, np.ndarray]:
        dx = u - cx
        dy = v - cy
        dist = np.sqrt(dx * dx + dy * dy)
        ang = np.arctan2(dy, dx)
        wobble = (periodic_fbm(u, v, ((4, 0.50), (8, 0.30), (16, 0.20)), seed=s) - 0.5) * (rad * 0.36)
        r = dist + wobble

        rim = np.exp(-((r - rad * 0.98) / (rad * 0.22)) ** 2) * 0.54
        bowl = -smoothstep(rad * 0.92, rad * 0.14, r) * 0.96
        h = rim + bowl
        return h, r / max(rad, 1e-4), ang

    h_pad, rn_pad, ang_pad = single_bowl(0.50, 0.50, radius, seed + 11)

    noise_fine_pad = periodic_fbm(u, v, ((16, 0.45), (32, 0.35), (64, 0.20)), seed=seed + 41, smooth=False)
    h_pad += (noise_fine_pad - 0.5) * 0.08 * smoothstep(1.6, 0.4, rn_pad)

    ndotl, _, _ = shade_heightfield(h_pad, strength=13.5 if on_rock else 9.5, pad=1)
    rn = rn_pad[1:-1, 1:-1]
    ang = ang_pad[1:-1, 1:-1]
    noise_fine = noise_fine_pad[1:-1, 1:-1]
    px_g = periodic_crisp_grain(u_i, v_i, TILE, seed=seed + 53)

    light_delta = ndotl - LIGHT_DIR[2]

    if on_rock:
        base_col = np.array([132.0, 110.0, 84.0], dtype=np.float32)
        lit_col = np.array([202.0, 174.0, 136.0], dtype=np.float32)
        shd_col = np.array([56.0, 44.0, 32.0], dtype=np.float32)
        char_col = np.array([38.0, 30.0, 24.0], dtype=np.float32)
    else:
        base_col = np.array([212.0, 172.0, 108.0], dtype=np.float32)
        lit_col = np.array([248.0, 218.0, 154.0], dtype=np.float32)
        shd_col = np.array([128.0, 92.0, 50.0], dtype=np.float32)
        char_col = np.array([80.0, 56.0, 32.0], dtype=np.float32)

    rgb = np.where(
        light_delta[..., None] >= 0.0,
        base_col + (lit_col - base_col) * np.clip(light_delta * 2.15, 0.0, 1.0)[..., None],
        base_col + (shd_col - base_col) * np.clip(-light_delta * 2.35, 0.0, 1.0)[..., None],
    )

    scorch = smoothstep(0.95, 0.14, rn) * (0.62 if on_rock else 0.44)
    rgb = rgb * (1.0 - scorch[..., None]) + char_col * scorch[..., None]
    rgb += ((noise_fine - 0.5) * 24.0 + (px_g - 0.5) * 18.0)[..., None]

    bowl_alpha = smoothstep(1.36, 0.68, rn)
    halo_alpha = smoothstep(1.88, 0.84, rn) * (0.34 if on_rock else 0.28) * (0.55 + 0.45 * noise_fine)

    # Sharp radial fracture lines (rock) or granular blast ejecta rays (sand)
    n_rays = int(rng.integers(7, 11))
    phase_off = float(rng.random() * 6.28)
    ray_sig = np.abs(np.sin(ang * (n_rays * 0.5) + phase_off + (noise_fine - 0.5) * 2.6))

    # Scattered shattered rock debris / blast gravel around crater rim
    f1_d, _, val_d, vx_d, vy_d = periodic_voronoi_grid(u_i, v_i, side=22, seed=seed + 71, jitter=0.90)
    deb_rad = 0.22 + 0.12 * ((val_d * 11.1) % 1.0)
    deb_ring = smoothstep(1.95, 1.05, rn) * smoothstep(0.55, 0.95, rn)
    deb_keep = (val_d > (0.64 if on_rock else 0.78)).astype(np.float32) * deb_ring
    deb_core = (1.0 - smoothstep(deb_rad * 0.5, deb_rad, f1_d)) * deb_keep
    deb_ndotl = np.clip((vx_d * LIGHT_DIR[0] + vy_d * LIGHT_DIR[1]) / np.maximum(deb_rad, 1e-4) * 1.5, -1.0, 1.0)
    deb_col = base_col + deb_ndotl[..., None] * np.array([54.0, 46.0, 36.0], dtype=np.float32)

    if on_rock:
        cracks = (1.0 - smoothstep(0.0, 0.11, ray_sig)) * smoothstep(2.35, 0.78, rn) * smoothstep(0.45, 0.88, rn)
        # Branching secondary micro-fractures around rock blast rim
        ray_sig2 = np.abs(np.sin(ang * (n_rays * 0.85) + phase_off + 1.3 + (noise_fine - 0.5) * 3.2))
        cracks2 = (1.0 - smoothstep(0.0, 0.075, ray_sig2)) * smoothstep(1.95, 0.85, rn) * smoothstep(0.65, 1.05, rn) * 0.72
        all_cracks = np.clip(np.maximum(cracks, cracks2), 0.0, 1.0)
        rgb = rgb * (1.0 - all_cracks[..., None] * 0.82) + np.array([34.0, 26.0, 20.0], dtype=np.float32) * (all_cracks[..., None] * 0.82)
        rgb = rgb * (1.0 - deb_core[..., None] * 0.90) + deb_col * (deb_core[..., None] * 0.90)
        alpha = np.clip(np.maximum(bowl_alpha * 0.96, np.maximum(halo_alpha, np.maximum(all_cracks * 0.90, deb_core * 0.94))), 0.0, 1.0)
    else:
        ejecta = (1.0 - smoothstep(0.0, 0.24, ray_sig)) * smoothstep(2.10, 0.84, rn) * smoothstep(0.62, 1.02, rn) * (0.28 + 0.26 * px_g)
        rgb = rgb * (1.0 - deb_core[..., None] * 0.80) + deb_col * (deb_core[..., None] * 0.80)
        alpha = np.clip(np.maximum(bowl_alpha * 0.92, np.maximum(halo_alpha, np.maximum(ejecta, deb_core * 0.82))), 0.0, 1.0)

    border_d = np.minimum(np.minimum(u_i, 1.0 - u_i), np.minimum(v_i, 1.0 - v_i))
    alpha *= smoothstep(0.0, 0.075, border_d)

    return to_uint8_rgba(rgb, alpha * 255.0)


def with_grown_craters(singles: Image.Image) -> Image.Image:
    """Cells 0 and 1 hold one small and one large crater. Every further hit moves two cells on, as on the
    console: cells 2 to 5 are made of the same two craters, each pair holding more and larger ones."""
    small, large = (singles.crop((i * TILE, 0, (i + 1) * TILE, TILE)) for i in range(2))
    sheet = Image.new("RGBA", (6 * TILE, TILE))
    sheet.paste(small, (0, 0))
    sheet.paste(large, (TILE, 0))
    grown = [
        [(small, 0.40, 0.62), (small, 0.66, 0.36)],
        [(large, 0.38, 0.40), (small, 0.72, 0.64)],
        [(large, 0.38, 0.62), (small, 0.72, 0.33)],
        [(large, 0.36, 0.33), (large, 0.68, 0.56), (small, 0.34, 0.74)],
    ]
    size = round(TILE * 0.8)
    for cell, craters in enumerate(grown, start=2):
        tile = Image.new("RGBA", (TILE, TILE))
        for crater, x, y in craters:
            layer = Image.new("RGBA", (TILE, TILE))
            layer.paste(crater.resize((size, size), Image.LANCZOS), (round(x * TILE - size / 2), round(y * TILE - size / 2)))
            tile = Image.alpha_composite(tile, layer)
        sheet.paste(tile, (cell * TILE, 0))
    return sheet


def build_rock_damage() -> Image.Image:
    specs = [
        (0.18, 1001),
        (0.26, 1013),
    ]
    sheet = np.zeros((TILE, len(specs) * TILE, 4), dtype=np.uint8)
    for i, (rad, seed) in enumerate(specs):
        sheet[:, i * TILE : (i + 1) * TILE] = _make_crater_tile(rad, seed, on_rock=True)
    return with_grown_craters(Image.fromarray(sheet, mode="RGBA"))


def _make_sand_crater_tile(
    radius: float,
    cx: float,
    cy: float,
    seed: int,
) -> np.ndarray:
    """
    Naturalized, dry, crisp granular sand blast crater (55-75% of tile, NOT a giant
    identical smooth beige bowl!). Integrates cleanly over both golden sand AND powdery
    orange spice with subtle charred center flecks and wind-blown sand scatter rims.
    """
    u, v = make_padded_uv(TILE, pad=1)
    u_i = u[1:-1, 1:-1]
    v_i = v[1:-1, 1:-1]
    rng = np.random.default_rng(seed)

    def sand_pit(pcx: float, pcy: float, rad: float, s: int) -> Tuple[np.ndarray, np.ndarray, np.ndarray]:
        dx = u - pcx
        dy = v - pcy
        # Slight organic elliptical asymmetry so no two craters feel like stamped circles
        ell = 0.88 + 0.24 * float(np.random.default_rng(s + 3).random())
        ang_rot = float(np.random.default_rng(s + 5).random() * math.pi)
        ca, sa = math.cos(ang_rot), math.sin(ang_rot)
        ex = dx * ca + dy * sa
        ey = (-dx * sa + dy * ca) * ell
        dist = np.sqrt(ex * ex + ey * ey)
        ang = np.arctan2(dy, dx)
        wobble = (periodic_fbm(u, v, ((4, 0.45), (8, 0.35), (16, 0.20)), seed=s) - 0.5) * (rad * 0.42)
        r = dist + wobble

        rim = np.exp(-((r - rad * 0.96) / (rad * 0.20)) ** 2) * 0.42
        bowl = -smoothstep(rad * 0.88, rad * 0.14, r) * 0.92
        return rim + bowl, r / max(rad, 1e-4), ang

    h_pad, rn_pad, ang_pad = sand_pit(cx, cy, radius, seed + 11)

    noise_fine_pad = periodic_fbm(u, v, ((24, 0.45), (48, 0.35), (96, 0.20)), seed=seed + 41, smooth=False)
    h_pad += (noise_fine_pad - 0.5) * 0.11 * smoothstep(1.45, 0.35, rn_pad)

    ndotl, _, _ = shade_heightfield(h_pad, strength=10.5, pad=1)
    rn = rn_pad[1:-1, 1:-1]
    ang = ang_pad[1:-1, 1:-1]
    noise_fine = noise_fine_pad[1:-1, 1:-1]
    px_g = periodic_crisp_grain(u_i, v_i, TILE, seed=seed + 53)
    px_g2 = periodic_crisp_grain(u_i, v_i, TILE // 2, seed=seed + 59)

    light_delta = ndotl - LIGHT_DIR[2]

    # Dry warm golden-amber desert sand blast palette (zero cool grey cast!)
    base_col = np.array([210.0, 168.0, 106.0], dtype=np.float32)
    lit_col = np.array([248.0, 218.0, 154.0], dtype=np.float32)
    shd_col = np.array([124.0, 86.0, 44.0], dtype=np.float32)
    char_col = np.array([68.0, 46.0, 26.0], dtype=np.float32)

    rgb = np.where(
        light_delta[..., None] >= 0.0,
        base_col + (lit_col - base_col) * np.clip(light_delta * 2.35, 0.0, 1.0)[..., None],
        base_col + (shd_col - base_col) * np.clip(-light_delta * 2.55, 0.0, 1.0)[..., None],
    )

    # Subtle dry charred center flecks (granular soot concentrated in pit bottom, NOT muddy blob)
    char_flecks = smoothstep(0.82, 0.12, rn) * (0.28 + 0.44 * np.clip((0.52 - px_g) / 0.52, 0.0, 1.0))
    rgb = rgb * (1.0 - char_flecks[..., None]) + char_col * char_flecks[..., None]
    rgb += ((noise_fine - 0.5) * 26.0 + (px_g - 0.5) * 24.0 + (px_g2 - 0.5) * 14.0)[..., None]

    # Compact, dry, crisp granular alpha falloff (fits within ~55-75% of tile!)
    pit_alpha = smoothstep(1.06, 0.52, rn) * 0.84
    rim_alpha = np.exp(-((rn - 0.96) / 0.24) ** 2) * (0.48 + 0.26 * np.abs(light_delta))

    # Fine wind-blown granular sand scatter & short dry ejecta streaks around rim
    n_rays = int(rng.integers(7, 11))
    phase_off = float(rng.random() * 6.28)
    ray_sig = np.abs(np.sin(ang * (n_rays * 0.5) + phase_off + (noise_fine - 0.5) * 2.8))
    ejecta = (
        (1.0 - smoothstep(0.0, 0.22, ray_sig))
        * smoothstep(1.62, 0.84, rn)
        * smoothstep(0.68, 0.98, rn)
        * (0.14 + 0.34 * px_g)
    )
    # Granular dry sand dust scatter ring breaking up the circular outline completely
    scatter_ring = smoothstep(1.48, 0.85, rn) * smoothstep(0.55, 0.92, rn) * smoothstep(0.38, 0.92, 0.55 * px_g + 0.45 * px_g2) * 0.36

    # Tiny scattered sand-clod / gravel flecks thrown around the rim
    f1_d, _, val_d, vx_d, vy_d = periodic_voronoi_grid(u_i, v_i, side=26, seed=seed + 71, jitter=0.90)
    deb_rad = 0.20 + 0.11 * ((val_d * 11.1) % 1.0)
    deb_ring = smoothstep(1.62, 0.95, rn) * smoothstep(0.55, 0.92, rn)
    deb_keep = (val_d > 0.78).astype(np.float32) * deb_ring
    deb_core = (1.0 - smoothstep(deb_rad * 0.45, deb_rad, f1_d)) * deb_keep
    deb_ndotl = np.clip((vx_d * LIGHT_DIR[0] + vy_d * LIGHT_DIR[1]) / np.maximum(deb_rad, 1e-4) * 1.5, -1.0, 1.0)
    deb_col = np.array([164.0, 126.0, 76.0], dtype=np.float32) + deb_ndotl[..., None] * np.array([58.0, 48.0, 34.0], dtype=np.float32)
    rgb = rgb * (1.0 - deb_core[..., None] * 0.82) + deb_col * (deb_core[..., None] * 0.82)

    alpha = np.clip(
        np.maximum(pit_alpha, np.maximum(rim_alpha * (0.68 + 0.32 * px_g), np.maximum(ejecta, np.maximum(scatter_ring, deb_core * 0.78)))),
        0.0, 1.0,
    )

    border_d = np.minimum(np.minimum(u_i, 1.0 - u_i), np.minimum(v_i, 1.0 - v_i))
    alpha *= smoothstep(0.0, 0.095, border_d)

    return to_uint8_rgba(rgb, alpha * 255.0)


def build_sand_damage() -> Image.Image:
    # Dry sand blast craters, ~55% and ~68% of the tile
    specs = [
        (0.165, 0.47, 0.52, 1103),
        (0.205, 0.53, 0.48, 1117),
    ]
    sheet = np.zeros((TILE, len(specs) * TILE, 4), dtype=np.uint8)
    for i, (rad, cx, cy, seed) in enumerate(specs):
        sheet[:, i * TILE : (i + 1) * TILE] = _make_sand_crater_tile(rad, cx, cy, seed)
    return with_grown_craters(Image.fromarray(sheet, mode="RGBA"))


# ---------------------------------------------------------------------------
# Tank Tracks: terrain_tracks.png (8x1 = 1152x144) &
#              terrain_tracks_variants.png (8x4 = 1152x576)
# Compass clockwise from North: matches Tile.cpp ((10 - i) % 8)
# ---------------------------------------------------------------------------

def _build_terrain_tracks_row(variant: int = 0) -> np.ndarray:
    row_img = np.zeros((TILE, 8 * TILE, 4), dtype=np.uint8)

    coords = np.arange(TILE, dtype=np.float32) + 0.5 - TILE * 0.5
    X, Y = np.meshgrid(coords, coords)
    u_grid = (np.arange(TILE, dtype=np.float32) + 0.5) / TILE
    uu, vv = np.meshgrid(u_grid, u_grid)

    headings = [
        (0.0, -1.0),                 # 0: N (UP)
        (0.70710678, -0.70710678),   # 1: NE (RIGHTUP)
        (1.0, 0.0),                  # 2: E (RIGHT)
        (0.70710678, 0.70710678),    # 3: SE (RIGHTDOWN)
        (0.0, 1.0),                  # 4: S (DOWN)
        (-0.70710678, 0.70710678),   # 5: SW (LEFTDOWN)
        (-1.0, 0.0),                 # 6: W (LEFT)
        (-0.70710678, -0.70710678),  # 7: NW (LEFTUP)
    ]

    scale = TILE / 48.0
    track_offset = 6.8 * scale   # ~20.4px half-spacing (~41px twin-tread gauge)
    track_half_w = 2.55 * scale  # ~7.65px half-width (slightly slimmer, more natural)

    # Interior fade helper so organic sand-fill/wobble varies inside the tile while
    # staying 100% continuous right at the tile boundaries!
    border_d = np.minimum(np.minimum(uu, 1.0 - uu), np.minimum(vv, 1.0 - vv))
    interior_env = smoothstep(0.03, 0.22, border_d)

    for col, (fx, fy) in enumerate(headings):
        rx, ry = -fy, fx
        along = X * fx + Y * fy
        perp = X * rx + Y * ry

        seed_base = 1201 + col * 37 + variant * 313
        # Organic sand-slippage edge wobble & partial wind-blown sand fill inside the tile
        wobble_n = (periodic_fbm(uu, vv, ((4, 0.55), (8, 0.45)), seed=seed_base + 3) - 0.5) * (2.6 * interior_env)
        sand_fill = smoothstep(0.32, 0.86, periodic_fbm(uu, vv, ((3, 0.50), (6, 0.30), (12, 0.20)), seed=seed_base + 7)) * interior_env
        cleat_wear = periodic_fbm(uu, vv, ((6, 0.45), (14, 0.35), (28, 0.20)), seed=seed_base + 11, smooth=False)
        grit = periodic_crisp_grain(uu, vv, TILE, seed=seed_base + 17)
        grit2 = periodic_crisp_grain(uu, vv, TILE // 2, seed=seed_base + 23)

        is_diag = (col % 2 == 1)
        # Integer cleat count per tile edge guarantees 100% seamless continuation across tiles!
        pitch = (TILE * math.sqrt(2.0) / 14.0) if is_diag else (TILE / 10.0)

        perp_w = perp + wobble_n
        d_left = np.abs(perp_w + track_offset)
        d_right = np.abs(perp_w - track_offset)
        d_track = np.minimum(d_left, d_right)

        # Slightly softer feathered sand-crumble edges instead of hard stamped rubber bars
        edge_soft = 1.9 + 0.9 * grit2
        in_track = 1.0 - smoothstep(track_half_w - edge_soft, track_half_w + edge_soft, d_track)
        center_slot = 1.0 - smoothstep(0.5, 2.2, d_track)

        # Softer, organically worn tread cleat impressions (subtle shadow + soft warm bevel)
        phase = ((along + 0.12 * d_track) / pitch) * 2.0 * math.pi
        cleat_raw = smoothstep(0.24, 0.72, 0.5 + 0.5 * np.sin(phase)) * (1.0 - 0.40 * center_slot)
        cleat_groove = cleat_raw * (0.62 + 0.38 * cleat_wear)
        cleat_bevel = smoothstep(0.50, 0.92, 0.5 + 0.5 * np.cos(phase)) * in_track * (1.0 - cleat_groove)

        # Gentle disturbed granular sand berms along tread flanks
        berm_dist = track_half_w + 3.0
        berm_l = np.exp(-((d_left - berm_dist) / 3.0) ** 2)
        berm_r = np.exp(-((d_right - berm_dist) / 3.0) ** 2)
        berm = np.maximum(berm_l, berm_r)

        sign_l = np.sign(perp_w + track_offset)
        sign_r = np.sign(perp_w - track_offset)
        side_sign = np.where(d_left < d_right, sign_l, sign_r)
        berm_nx = rx * side_sign
        berm_ny = ry * side_sign
        berm_lit = berm_nx * LIGHT_DIR[0] + berm_ny * LIGHT_DIR[1]

        # Warm pressed desert sand shadow tones (less dark/harsh than rubber stamps, still readable at 1x)
        dark_cleat = np.array([100.0, 70.0, 38.0], dtype=np.float32)
        soft_bed = np.array([156.0, 118.0, 68.0], dtype=np.float32)
        bevel_hi = np.array([238.0, 206.0, 148.0], dtype=np.float32)
        hi_sand = np.array([244.0, 216.0, 158.0], dtype=np.float32)
        shd_sand = np.array([148.0, 110.0, 60.0], dtype=np.float32)

        tread_rgb = soft_bed * (1.0 - cleat_groove[..., None]) + dark_cleat * cleat_groove[..., None]
        tread_rgb = tread_rgb * (1.0 - cleat_bevel[..., None] * 0.32) + bevel_hi * (cleat_bevel[..., None] * 0.32)
        # Tasteful pressed-sand alpha: clearly readable without harsh dark bars
        tread_alpha = in_track * (0.20 + 0.36 * cleat_groove + 0.10 * center_slot)

        berm_rgb = np.where(berm_lit[..., None] >= 0.0, hi_sand, shd_sand)
        berm_alpha = berm * (0.15 + 0.12 * np.abs(berm_lit))

        total_a = np.clip(tread_alpha + berm_alpha * (1.0 - tread_alpha), 0.0, 1.0)
        denom = np.maximum(total_a, 1e-5)
        rgb = (tread_rgb * tread_alpha[..., None] + berm_rgb * (berm_alpha * (1.0 - tread_alpha))[..., None]) / denom[..., None]

        # Partial wind-blown sand fill & granular texture breaking up uniformity per variant
        variant_fade = 0.24 + 0.34 * (variant / 3.0)
        # Localized sand-collapse pockets partially filling a stretch of one tread
        drift_mask = smoothstep(0.42 - 0.08 * variant, 0.86, sand_fill)
        total_a *= (1.0 - drift_mask * variant_fade)
        # Subtle uneven left-vs-right tread weight per variant (like driving over sloped sand)
        side_bias = 1.0 + (0.14 if (variant == 1) else (-0.14 if (variant == 2) else 0.0)) * np.where(d_left < d_right, 1.0, -1.0) * interior_env
        total_a *= np.clip(side_bias, 0.72, 1.15)
        rgb += ((grit - 0.5) * 22.0 + (grit2 - 0.5) * 14.0)[..., None]
        total_a *= (0.72 + 0.28 * grit)

        row_img[:, col * TILE : (col + 1) * TILE] = to_uint8_rgba(rgb, total_a * 255.0)

    return row_img


def build_terrain_tracks() -> Image.Image:
    return Image.fromarray(_build_terrain_tracks_row(0), mode="RGBA")


def build_terrain_tracks_variants(num_variants: int = 4) -> Image.Image:
    rows = [_build_terrain_tracks_row(v) for v in range(num_variants)]
    return Image.fromarray(np.concatenate(rows, axis=0), mode="RGBA")


# ---------------------------------------------------------------------------
# Destroyed Structure Rubble: destroyed_structure.png (14x1 = 2016x144)
# ---------------------------------------------------------------------------

def _make_rubble_tile(
    conn_up: bool,
    conn_right: bool,
    conn_down: bool,
    conn_left: bool,
    density: float,
    seed: int,
    has_girders: bool = True,
) -> np.ndarray:
    u, v = make_padded_uv(TILE, pad=1)
    u_i = u[1:-1, 1:-1]
    v_i = v[1:-1, 1:-1]
    rng = np.random.default_rng(seed)

    mask = (1 if conn_up else 0) | (2 if conn_right else 0) | (4 if conn_down else 0) | (8 if conn_left else 0)
    sdf = autotile_sdf(u, v, mask, inset=0.14, corner_p=3.0)
    edge_n = periodic_fbm(u, v, ((4, 0.50), (8, 0.30), (16, 0.20)), seed=seed + 3) - 0.5
    footprint = smoothstep(-0.04, 0.14, sdf + edge_n * 0.12)[1:-1, 1:-1]

    # Multi-scale shattered concrete blocks + finer rubble gravel
    _, vor_e, vor_c, _, _ = periodic_voronoi_grid(u, v, side=6, seed=seed + 19, jitter=0.88)
    _, vor_e2, vor_c2, _, _ = periodic_voronoi_grid(u, v, side=14, seed=seed + 29, jitter=0.90)
    fbm_r = periodic_fbm(u, v, ((12, 0.45), (24, 0.35), (48, 0.20)), seed=seed + 37, smooth=False)

    chunks_big = smoothstep(0.03, 0.13, vor_e) * (0.35 + 0.65 * vor_c)
    chunks_sm = smoothstep(0.02, 0.12, vor_e2) * (0.30 + 0.70 * vor_c2)
    env_pad = smoothstep(-0.05, 0.14, sdf + edge_n * 0.12)
    h_pad = env_pad * (0.24 * fbm_r + 0.48 * chunks_big + 0.28 * chunks_sm)
    ndotl, _, _ = shade_heightfield(h_pad, strength=14.0, pad=1)

    conc_mid = np.array([138.0, 128.0, 112.0], dtype=np.float32)
    conc_lit = np.array([196.0, 182.0, 158.0], dtype=np.float32)
    conc_shd = np.array([58.0, 50.0, 42.0], dtype=np.float32)
    soot_col = np.array([38.0, 32.0, 27.0], dtype=np.float32)
    rust_col = np.array([112.0, 66.0, 42.0], dtype=np.float32)
    metal_col = np.array([86.0, 90.0, 94.0], dtype=np.float32)

    light_delta = ndotl - LIGHT_DIR[2]
    rgb = np.where(
        light_delta[..., None] >= 0.0,
        conc_mid + (conc_lit - conc_mid) * np.clip(light_delta * 2.1, 0.0, 1.0)[..., None],
        conc_mid + (conc_shd - conc_mid) * np.clip(-light_delta * 2.3, 0.0, 1.0)[..., None],
    )

    vc_i = vor_c[1:-1, 1:-1]
    ve_i = vor_e[1:-1, 1:-1]
    vc2_i = vor_c2[1:-1, 1:-1]
    ve2_i = vor_e2[1:-1, 1:-1]
    px_g = periodic_crisp_grain(u_i, v_i, TILE, seed=seed + 59)

    # Rusted & scorched armor plate shards mixed among fractured concrete blocks
    rust_mask = ((vc_i > 0.70) & (vc_i < 0.84)).astype(np.float32) * smoothstep(0.03, 0.11, ve_i)
    metal_mask = ((vc2_i > 0.84)).astype(np.float32) * smoothstep(0.03, 0.11, ve2_i)
    rgb = rgb * (1.0 - rust_mask[..., None] * 0.62) + rust_col * (rust_mask[..., None] * 0.62)
    rgb = rgb * (1.0 - metal_mask[..., None] * 0.45) + metal_col * (metal_mask[..., None] * 0.45)
    rgb += ((px_g - 0.5) * 20.0)[..., None]

    soot = smoothstep(0.25, 0.92, footprint) * (0.26 + 0.34 * (1.0 - fbm_r[1:-1, 1:-1])) * density
    rgb = rgb * (1.0 - soot[..., None]) + soot_col * soot[..., None]

    chunk_alpha = np.maximum(
        smoothstep(0.02, 0.09, ve_i) * smoothstep(0.22, 0.52, vc_i + footprint * 0.42),
        smoothstep(0.02, 0.10, ve2_i) * smoothstep(0.42, 0.72, vc2_i + footprint * 0.35),
    )
    ash_alpha = smoothstep(0.08, 0.75, footprint) * (0.44 + 0.34 * density) * (0.85 + 0.15 * px_g)
    alpha = np.clip(np.maximum(ash_alpha, chunk_alpha * smoothstep(0.02, 0.26, footprint)), 0.0, 1.0)

    # Crisp 144px twisted steel I-beam girders + protruding rebar rods with drop shadows
    if has_girders:
        px = np.arange(TILE, dtype=np.float32)
        X, Y = np.meshgrid(px, px)
        n_bars = int(rng.integers(3, 6))
        for b_idx in range(n_bars):
            cx = float(rng.uniform(34.0, 110.0))
            cy = float(rng.uniform(34.0, 110.0))
            ang = float(rng.uniform(0.0, math.pi))
            half_len = float(rng.uniform(20.0, 44.0))
            width = 3.2 if b_idx < 2 else 1.8  # main I-beams + thinner rebar
            ca, sa = math.cos(ang), math.sin(ang)

            t = (X - cx) * ca + (Y - cy) * sa
            d = -(X - cx) * sa + (Y - cy) * ca
            bar = (np.abs(t) <= half_len) & (np.abs(d) <= width)
            bar_f = bar.astype(np.float32) * smoothstep(0.16, 0.46, footprint)

            # Cast drop shadow SE (+3, +3)
            t_s = ((X - 3.0) - cx) * ca + ((Y - 3.0) - cy) * sa
            d_s = -((X - 3.0) - cx) * sa + ((Y - 3.0) - cy) * ca
            bar_shd = ((np.abs(t_s) <= half_len) & (np.abs(d_s) <= width + 0.6)).astype(np.float32) * smoothstep(0.16, 0.46, footprint) * (1.0 - bar_f)
            rgb *= (1.0 - bar_shd[..., None] * 0.45)

            # Metallic flange shading (lit top flange, dark recessed web, specular edge)
            bar_hi = ((np.abs(t) <= half_len) & (d >= -width) & (d <= -width * 0.15)).astype(np.float32) * bar_f
            bar_lo = ((np.abs(t) <= half_len) & (d > width * 0.25) & (d <= width)).astype(np.float32) * bar_f
            base_steel = np.array([76.0, 70.0, 66.0], dtype=np.float32) if b_idx < 2 else np.array([98.0, 66.0, 48.0], dtype=np.float32)
            girder_rgb = (
                base_steel
                + bar_hi[..., None] * np.array([62.0, 58.0, 52.0], dtype=np.float32)
                - bar_lo[..., None] * np.array([34.0, 30.0, 28.0], dtype=np.float32)
            )
            rgb = rgb * (1.0 - bar_f[..., None]) + girder_rgb * bar_f[..., None]
            alpha = np.maximum(alpha, bar_f * 0.96)

    if not conn_up:
        alpha *= smoothstep(0.0, 0.14, v_i)
    if not conn_down:
        alpha *= smoothstep(0.0, 0.14, 1.0 - v_i)
    if not conn_left:
        alpha *= smoothstep(0.0, 0.14, u_i)
    if not conn_right:
        alpha *= smoothstep(0.0, 0.14, 1.0 - u_i)

    return to_uint8_rgba(rgb, alpha * 255.0)


def build_destroyed_structures() -> Image.Image:
    specs = [
        (False, False, False, False, 0.65, 1301, False),
        (False, True,  True,  False, 0.85, 1307, True),
        (False, True,  True,  False, 0.80, 1319, True),
        (False, True,  True,  True,  0.88, 1327, True),
        (False, False, True,  True,  0.80, 1361, True),
        (True,  True,  True,  False, 0.90, 1367, True),
        (True,  True,  True,  True,  1.00, 1373, True),
        (True,  False, True,  True,  0.90, 1381, True),
        (True,  True,  False, False, 0.80, 1399, True),
        (True,  True,  False, True,  0.88, 1409, True),
        (True,  False, False, True,  0.80, 1423, True),
        (False, False, True,  True,  0.85, 1427, True),
        (True,  True,  False, False, 0.85, 1429, True),
        (True,  False, False, True,  0.85, 1433, True),
    ]
    sheet = np.zeros((TILE, len(specs) * TILE, 4), dtype=np.uint8)
    for i, spec in enumerate(specs):
        sheet[:, i * TILE : (i + 1) * TILE] = _make_rubble_tile(*spec)
    return Image.fromarray(sheet, mode="RGBA")


# ---------------------------------------------------------------------------
# Soft Shroud (terrain_hidden.png) & Soft Fog (terrain_hiddenfog.png)
# 16x1 = 2304x144 RGBA, bitmask m = up(1) | right(2) | down(4) | left(8)
# ---------------------------------------------------------------------------

def build_soft_mask_sheet(
    rgb_color: Tuple[int, int, int],
    max_alpha: int,
    reach: float,
    noise_amp: float,
    seed: int,
) -> Image.Image:
    """
    16x1 soft feathered shroud / fog-of-war mask sheet at 144x144.
    Bitmask m = up(1) | right(2) | down(4) | left(8).
    Organically rounded 45-degree superellipse curves (corner_p = 1.72) with
    exact C1 continuity across straight edges and tile 15!
    """
    sheet = np.zeros((TILE, 16 * TILE, 4), dtype=np.uint8)
    coords = (np.arange(TILE, dtype=np.float32) + 0.5) / float(TILE)
    u, v = np.meshgrid(coords, coords)

    mist = periodic_fbm(u, v, ((2, 0.55), (4, 0.30), (8, 0.15)), seed=seed) - 0.5
    corner_p = 1.72

    def edge_cov(d: np.ndarray) -> np.ndarray:
        local_reach = reach + mist * noise_amp
        t = np.clip(d / np.maximum(local_reach, 0.10), 0.0, 1.0)
        c = 0.5 * (1.0 + np.cos(math.pi * t))
        return (c ** 1.15).astype(np.float32)

    def corner_cov(ox: float, oy: float) -> np.ndarray:
        d_open = (np.power(np.abs(u - ox), corner_p) + np.power(np.abs(v - oy), corner_p)) ** (1.0 / corner_p)
        d_eff = np.maximum(0.0, 1.0 - d_open)
        return edge_cov(d_eff)

    for m in range(16):
        tile = np.zeros((TILE, TILE, 4), dtype=np.uint8)
        tile[..., 0] = rgb_color[0]
        tile[..., 1] = rgb_color[1]
        tile[..., 2] = rgb_color[2]

        if m == 0:
            tile[..., 3] = 0
        elif m == 15:
            tile[..., 3] = max_alpha
        else:
            up = bool(m & 1)
            right = bool(m & 2)
            down = bool(m & 4)
            left = bool(m & 8)

            inv_cov = np.ones((TILE, TILE), dtype=np.float32)

            has_ul = up and left
            has_ur = up and right
            has_dl = down and left
            has_dr = down and right

            if has_ul:
                inv_cov *= (1.0 - corner_cov(1.0, 1.0))
            if has_ur:
                inv_cov *= (1.0 - corner_cov(0.0, 1.0))
            if has_dl:
                inv_cov *= (1.0 - corner_cov(1.0, 0.0))
            if has_dr:
                inv_cov *= (1.0 - corner_cov(0.0, 0.0))

            if up and not (has_ul or has_ur):
                inv_cov *= (1.0 - edge_cov(v))
            if down and not (has_dl or has_dr):
                inv_cov *= (1.0 - edge_cov(1.0 - v))
            if left and not (has_ul or has_dl):
                inv_cov *= (1.0 - edge_cov(u))
            if right and not (has_ur or has_dr):
                inv_cov *= (1.0 - edge_cov(1.0 - u))

            cov = 1.0 - inv_cov
            a_u8 = np.clip(np.rint(cov * max_alpha), 0, max_alpha).astype(np.uint8)
            tile[..., 3] = a_u8
            visible = a_u8 > 0
            tile[..., :3] = np.where(visible[..., None], tile[..., :3], 0)

        sheet[:, m * TILE : (m + 1) * TILE] = tile

    return Image.fromarray(sheet, mode="RGBA")


# ---------------------------------------------------------------------------
# Visual Verification 1:1 Native 144px/tile Composite
# ---------------------------------------------------------------------------

def render_preview(
    sand_macro_img: Image.Image,
    rock_macro_img: Image.Image,
    mtn_macro_img: Image.Image,
    rock_alpha_img: Image.Image,
    mtn_alpha_img: Image.Image,
    out_path: Path,
) -> None:
    """
    Renders a crisp 1:1 native 144 px/tile verification composite (16x11 tiles = 2304x1584)
    using the EXACT C++ compositing pipeline across all 3 mandatory playtest scenes:
      1) Left (cols 0..7, rows 0..10): Rock-to-sand staircase, corners, 1-tile peninsula,
         1-tile rock island, and large 4x4 rock plateau using terrain_sand_macro +
         terrain_rock_alpha (incl. concave fillets 16..19 on Sand) + terrain_rock_macro.
      2) Top-right (cols 8..15, rows 0..5): Razor mountain cliff mass (corners, staircase,
         1-tile peninsula, 1-tile island, multi-tile mesa top) sitting DIRECTLY ON SAND
         using terrain_sand_macro + terrain_mountain_alpha + terrain_mountain_macro.
      3) Bottom-right (cols 8..15, rows 6..10): Razor mountain cliff sitting on a
         ROCK + SAND mixed corner using terrain_sand_macro + terrain_rock_alpha +
         terrain_rock_macro + terrain_mountain_alpha + terrain_mountain_macro.
    Legend:
      S = Sand
      R = Rock (over Sand)
      M = Mountain directly on Sand (NO rock buffer!)
      B = Mountain sitting on Rock (rock under mountain, mixed rock+sand neighbors!)
    """
    grid = [
        # 01234567 | 89012345
        list("SSSSSSSSSSSSSSSS"),  # 0
        list("SRRRRRSSTMMMMMSS".replace("T", "S")),  # 1
        list("SRRRRRSSSMMMMMSS"),  # 2
        list("SRRRRRRSSSMMMMSS"),  # 3
        list("SRRRRRRSSSMMMSSS"),  # 4
        list("SSRRRRSSSMSMMSSS"),  # 5
        list("SSRRRSSSSSSSSSSS"),  # 6
        list("SSRRSRSSSRRRSSSS"),  # 7
        list("SSSRSSSSSRBBMMSS"),  # 8
        list("SRSSSSSSSRBBMMSS"),  # 9
        list("SSSSSSSSSRRRSSSS"),  # 10
    ]
    H = len(grid)
    W = len(grid[0])

    def is_rock(x: int, y: int) -> bool:
        if x < 0 or y < 0 or x >= W or y >= H:
            return False
        # Note: 'M' is Mountain directly on Sand (does NOT trigger rock underneath)
        # 'B' is Mountain on Rock (both rock and mountain)
        return grid[y][x] in ("R", "B")

    def is_mtn(x: int, y: int) -> bool:
        if x < 0 or y < 0 or x >= W or y >= H:
            return False
        return grid[y][x] in ("M", "B")

    def bitmask(pred, x: int, y: int) -> int:
        return (
            (1 if pred(x, y - 1) else 0)
            | (2 if pred(x + 1, y) else 0)
            | (4 if pred(x, y + 1) else 0)
            | (8 if pred(x - 1, y) else 0)
        )

    def get_strip_cell(sheet: Image.Image, idx: int) -> Image.Image:
        return sheet.crop((idx * TILE, 0, (idx + 1) * TILE, TILE))

    def get_macro_tile(macro_sheet: Image.Image, x: int, y: int) -> Image.Image:
        c = x % MACRO_TILES
        r = y % MACRO_TILES
        return macro_sheet.crop((c * TILE, r * TILE, (c + 1) * TILE, (r + 1) * TILE))

    canvas = Image.new("RGBA", (W * TILE, H * TILE), (18, 16, 14, 255))

    for y in range(H):
        for x in range(W):
            ch = grid[y][x]
            px, py = x * TILE, y * TILE

            # 1) Base ground layer: continuous 3x3 sand macro underneath everything
            canvas.paste(get_macro_tile(sand_macro_img, x, y).convert("RGBA"), (px, py))

            # 2) Rock layer: RockFull uses 3x3 rock macro; rock borders alpha-composite over sand!
            if ch in ("R", "B"):
                rm = bitmask(is_rock, x, y)
                if rm == 0x0F:
                    canvas.paste(get_macro_tile(rock_macro_img, x, y).convert("RGBA"), (px, py))
                else:
                    canvas.alpha_composite(get_strip_cell(rock_alpha_img, rm), (px, py))
            elif ch == "S":
                # Concave inner-corner fillets (Cells 16..19) on Sand whenever two adjacent cardinal neighbors are Rock
                up_r = is_rock(x, y - 1)
                rt_r = is_rock(x + 1, y)
                dn_r = is_rock(x, y + 1)
                lt_r = is_rock(x - 1, y)
                if up_r and lt_r:
                    canvas.alpha_composite(get_strip_cell(rock_alpha_img, 16), (px, py))
                if up_r and rt_r:
                    canvas.alpha_composite(get_strip_cell(rock_alpha_img, 17), (px, py))
                if dn_r and rt_r:
                    canvas.alpha_composite(get_strip_cell(rock_alpha_img, 18), (px, py))
                if dn_r and lt_r:
                    canvas.alpha_composite(get_strip_cell(rock_alpha_img, 19), (px, py))

            # 3) Mountain layer: MountainFull uses 3x3 mesa macro; cliff edges alpha-composite over sand OR rock!
            if ch in ("M", "B"):
                mm = bitmask(is_mtn, x, y)
                if mm == 0x0F:
                    canvas.paste(get_macro_tile(mtn_macro_img, x, y).convert("RGBA"), (px, py))
                else:
                    canvas.alpha_composite(get_strip_cell(mtn_alpha_img, mm), (px, py))

    out_path.parent.mkdir(parents=True, exist_ok=True)
    save_png(canvas.convert("RGB"), out_path)


def main() -> None:
    parser = argparse.ArgumentParser(description="Generate DuneCity High Res (144px) terrain assets.")
    parser.add_argument(
        "--all",
        action="store_true",
        help="Regenerate ALL terrain, spice strip, crater, track, rubble, and shroud sheets.",
    )
    args = parser.parse_args()

    OUT_DIR.mkdir(parents=True, exist_ok=True)
    PREVIEW_DIR.mkdir(parents=True, exist_ok=True)

    print(f"Generating seamless true-HD base surfaces ({TILE}x{TILE}) & 3x3 macro sheets ({MACRO}x{MACRO})...")
    sand_rgb, _ = build_sand_base()
    rock_rgb, _ = build_rock_base()
    rock_macro_rgb = build_rock_macro()
    mesa_top_rgb = build_mesa_top_base()
    mesa_top_macro_rgb = build_mesa_top_macro()

    rock_macro_img = Image.fromarray(to_uint8_rgb(rock_macro_rgb), mode="RGB")
    mtn_macro_img = Image.fromarray(to_uint8_rgb(mesa_top_macro_rgb), mode="RGB")
    save_png(rock_macro_img, OUT_DIR / "terrain_rock_macro.png")
    save_png(mtn_macro_img, OUT_DIR / "terrain_mountain_macro.png")

    print(
        f"  Mean RGBs -> Rock: {tuple(round(float(x), 1) for x in rock_rgb.mean(axis=(0, 1)))}, "
        f"RockMacro: {tuple(round(float(x), 1) for x in rock_macro_rgb.mean(axis=(0, 1)))}, "
        f"MesaTop: {tuple(round(float(x), 1) for x in mesa_top_rgb.mean(axis=(0, 1)))}, "
        f"MesaMacro: {tuple(round(float(x), 1) for x in mesa_top_macro_rgb.mean(axis=(0, 1)))}"
    )
    print(
        f"  Std  RGBs -> Rock: {tuple(round(float(x), 1) for x in rock_rgb.std(axis=(0, 1)))}, "
        f"RockMacro: {tuple(round(float(x), 1) for x in rock_macro_rgb.std(axis=(0, 1)))}, "
        f"MesaTop: {tuple(round(float(x), 1) for x in mesa_top_rgb.std(axis=(0, 1)))}, "
        f"MesaMacro: {tuple(round(float(x), 1) for x in mesa_top_macro_rgb.std(axis=(0, 1)))}"
    )

    print("Building alpha-composited rock & mountain cliff strips...")
    rock_alpha_img = build_rock_alpha_sheet(rock_rgb)
    mtn_alpha_img = build_mountain_alpha_sheet(mesa_top_rgb)
    save_png(rock_alpha_img, OUT_DIR / "terrain_rock_alpha.png")
    save_png(mtn_alpha_img, OUT_DIR / "terrain_mountain_alpha.png")

    print("Generating Rock & Razor Mesa Cliff fallback autotiles for terrain.png...")
    rock_tiles = [build_rock_autotile(m, sand_rgb, rock_rgb) for m in range(16)]
    mtn_tiles = [build_mountain_autotile(m, rock_rgb, mesa_top_rgb) for m in range(16)]

    terrain_path = OUT_DIR / "terrain.png"
    if args.all or not terrain_path.exists():
        slab_half, slab_dest, slab_clean = build_slabs(rock_rgb, sand_rgb)
        sand_macro_rgb = build_sand_macro()
        dunes_macro_rgb = build_dunes_macro(sand_macro_rgb)
        spice_macro_rgb, thick_spice_macro_rgb = build_spice_macros(SPICE_PALETTES["standard"], sand_macro_rgb)
        sand_macro_img = Image.fromarray(to_uint8_rgb(sand_macro_rgb), mode="RGB")
        dunes_macro_img = Image.fromarray(to_uint8_rgb(dunes_macro_rgb), mode="RGB")
        spice_macro_img = Image.fromarray(to_uint8_rgb(spice_macro_rgb), mode="RGB")
        thick_spice_macro_img = Image.fromarray(to_uint8_rgb(thick_spice_macro_rgb), mode="RGB")
        save_png(sand_macro_img, OUT_DIR / "terrain_sand_macro.png")
        save_png(dunes_macro_img, OUT_DIR / "terrain_dunes_macro.png")
        save_png(spice_macro_img, OUT_DIR / "terrain_spice_macro.png")
        save_png(thick_spice_macro_img, OUT_DIR / "terrain_thick_spice_macro.png")

        dune_tiles = [build_dunes_autotile(m, sand_rgb) for m in range(16)]
        special_bloom = build_spice_bloom(sand_rgb, SPICE_PALETTES["standard"], special=True)

        variant_files = [
            ("standard", "terrain.png"),
            ("green", "terrain_green_spice_tiles.png"),
            ("red", "terrain_red_spice_tiles.png"),
            ("palelilac", "terrain_palelilac_spice_tiles.png"),
            ("white", "terrain_white_spice_tiles.png"),
        ]
        for variant, filename in variant_files:
            print(f"Building {filename}...")
            img = build_terrain_sheet(
                sand_rgb, rock_rgb, slab_half, slab_dest, slab_clean,
                rock_tiles, dune_tiles, mtn_tiles, special_bloom, variant,
            )
            if variant == "standard":
                save_png(img, OUT_DIR / filename)
            else:
                arr = np.array(img)
                strip = np.zeros((3 * TILE, COLS * TILE, 3), dtype=np.uint8)
                for i in range(33):
                    sr, sc = divmod(52 + i, COLS)
                    dr, dc = divmod(i, COLS)
                    strip[dr * TILE:(dr + 1) * TILE, dc * TILE:(dc + 1) * TILE] = (
                        arr[sr * TILE:(sr + 1) * TILE, sc * TILE:(sc + 1) * TILE]
                    )
                save_png(Image.fromarray(strip, mode="RGB"), OUT_DIR / filename)

        print("Building craters, tracks, rubble, shroud, and fog sheets...")
        save_png(build_rock_damage(), OUT_DIR / "rock_damage.png")
        save_png(build_sand_damage(), OUT_DIR / "sand_damage.png")
        save_png(build_terrain_tracks(), OUT_DIR / "terrain_tracks.png")
        save_png(build_terrain_tracks_variants(4), OUT_DIR / "terrain_tracks_variants.png")
        save_png(build_destroyed_structures(), OUT_DIR / "destroyed_structure.png")
        save_png(
            build_soft_mask_sheet(rgb_color=(0, 0, 0), max_alpha=255, reach=0.31, noise_amp=0.09, seed=1501),
            OUT_DIR / "terrain_hidden.png",
        )
        save_png(
            build_soft_mask_sheet(rgb_color=(12, 16, 28), max_alpha=122, reach=0.34, noise_amp=0.08, seed=1511),
            OUT_DIR / "terrain_hiddenfog.png",
        )
        written_files = [
            "terrain.png",
            "terrain_sand_macro.png",
            "terrain_dunes_macro.png",
            "terrain_rock_macro.png",
            "terrain_mountain_macro.png",
            "terrain_spice_macro.png",
            "terrain_thick_spice_macro.png",
            "terrain_rock_alpha.png",
            "terrain_mountain_alpha.png",
            "terrain_green_spice_tiles.png",
            "terrain_red_spice_tiles.png",
            "terrain_palelilac_spice_tiles.png",
            "terrain_white_spice_tiles.png",
            "rock_damage.png",
            "sand_damage.png",
            "terrain_hidden.png",
            "terrain_hiddenfog.png",
            "terrain_tracks.png",
            "terrain_tracks_variants.png",
            "destroyed_structure.png",
        ]
    else:
        # Regenerate macro sheets (sand, dunes, rock, mountain, thin/thick spice) and softer varied tracks,
        # while keeping existing slabs, craters, rubble, and shroud intact!
        print("Updating 4x4 macro terrain sheets (sand, dunes, rock, mountain, spice) and varied tracks...")
        sand_macro_rgb = build_sand_macro()
        dunes_macro_rgb = build_dunes_macro(sand_macro_rgb)
        spice_macro_rgb, thick_spice_macro_rgb = build_spice_macros(SPICE_PALETTES["standard"], sand_macro_rgb)
        sand_macro_img = Image.fromarray(to_uint8_rgb(sand_macro_rgb), mode="RGB")
        dunes_macro_img = Image.fromarray(to_uint8_rgb(dunes_macro_rgb), mode="RGB")
        spice_macro_img = Image.fromarray(to_uint8_rgb(spice_macro_rgb), mode="RGB")
        thick_spice_macro_img = Image.fromarray(to_uint8_rgb(thick_spice_macro_rgb), mode="RGB")
        save_png(sand_macro_img, OUT_DIR / "terrain_sand_macro.png")
        save_png(dunes_macro_img, OUT_DIR / "terrain_dunes_macro.png")
        save_png(spice_macro_img, OUT_DIR / "terrain_spice_macro.png")
        save_png(thick_spice_macro_img, OUT_DIR / "terrain_thick_spice_macro.png")
        save_png(build_terrain_tracks(), OUT_DIR / "terrain_tracks.png")
        save_png(build_terrain_tracks_variants(4), OUT_DIR / "terrain_tracks_variants.png")
        sheet = np.array(Image.open(terrain_path).convert("RGB"))
        for m in range(16):
            for base_idx, tile_rgb in ((0x04, rock_tiles[m]), (0x24, mtn_tiles[m])):
                idx = base_idx + m
                col = idx % COLS
                row = idx // COLS
                sheet[row * TILE : (row + 1) * TILE, col * TILE : (col + 1) * TILE] = to_uint8_rgb(tile_rgb)
        save_png(Image.fromarray(sheet, mode="RGB"), terrain_path)
        written_files = [
            "terrain.png",
            "terrain_sand_macro.png",
            "terrain_dunes_macro.png",
            "terrain_rock_macro.png",
            "terrain_mountain_macro.png",
            "terrain_spice_macro.png",
            "terrain_thick_spice_macro.png",
            "terrain_rock_alpha.png",
            "terrain_mountain_alpha.png",
            "terrain_tracks.png",
            "terrain_tracks_variants.png",
        ]

    preview_path = PREVIEW_DIR / "terrain_preview.png"
    print(f"Rendering 1:1 native 144px verification composite to {preview_path}...")
    render_preview(
        sand_macro_img,
        rock_macro_img,
        mtn_macro_img,
        rock_alpha_img,
        mtn_alpha_img,
        preview_path,
    )

    print("Done! Written files:")
    total_bytes = 0
    for fname in written_files:
        p = OUT_DIR / fname
        sz = p.stat().st_size
        total_bytes += sz
        im = Image.open(p)
        print(f"  {fname:34s} {im.size[0]}x{im.size[1]} {im.mode:4s} ({sz / 1024:.1f} KB)")
    print(f"  TOTAL ({len(written_files)} files): {total_bytes / (1024 * 1024):.2f} MB")


if __name__ == "__main__":
    main()

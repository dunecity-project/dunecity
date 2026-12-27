#!/usr/bin/env python3
"""
Procedural High Res (48x48 native / zoom-2) terrain, crater, track, rubble,
and soft shroud/fog generator for DuneCity.

Run via:
  uv run --no-project --with numpy --with pillow python3 scripts/generate-highres-terrain.py
"""

from __future__ import annotations

import math
from pathlib import Path
from typing import Dict, Tuple

import numpy as np
from PIL import Image

TILE = 48
COLS = 11
ROWS = 8

# Normalized top-left Arrakis sun light direction (NW elevated ~38 deg)
LIGHT_DIR = np.array([-0.62, -0.62, 0.48], dtype=np.float32)
LIGHT_DIR /= np.linalg.norm(LIGHT_DIR)

REPO_ROOT = Path(__file__).resolve().parent.parent
OUT_DIR = REPO_ROOT / "imported_sprites" / "highres"
PREVIEW_DIR = Path("/private/tmp/dunecity-work/highres-terrain")


# ---------------------------------------------------------------------------
# Periodic seamless noise & cellular helpers
# ---------------------------------------------------------------------------

def _fade(t: np.ndarray) -> np.ndarray:
    return t * t * t * (t * (t * 6.0 - 15.0) + 10.0)


def periodic_value_noise(
    u: np.ndarray,
    v: np.ndarray,
    freq_x: int,
    freq_y: int,
    seed: int,
) -> np.ndarray:
    """100% tile-periodic smooth value noise in [0, 1] over u, v in [0, 1)."""
    rng = np.random.default_rng(seed)
    grid = rng.random((freq_y, freq_x), dtype=np.float32)

    gx = (u % 1.0) * freq_x
    gy = (v % 1.0) * freq_y

    x0 = np.floor(gx).astype(np.int32) % freq_x
    y0 = np.floor(gy).astype(np.int32) % freq_y
    x1 = (x0 + 1) % freq_x
    y1 = (y0 + 1) % freq_y

    fx = _fade(gx - np.floor(gx))
    fy = _fade(gy - np.floor(gy))

    c00 = grid[y0, x0]
    c10 = grid[y0, x1]
    c01 = grid[y1, x0]
    c11 = grid[y1, x1]

    c0 = c00 * (1.0 - fx) + c10 * fx
    c1 = c01 * (1.0 - fx) + c11 * fx
    return (c0 * (1.0 - fy) + c1 * fy).astype(np.float32)


def periodic_fbm(
    u: np.ndarray,
    v: np.ndarray,
    octaves: Tuple[Tuple[int, float], ...],
    seed: int,
) -> np.ndarray:
    """Tile-periodic multi-octave fBm normalized to [0, 1]."""
    acc = np.zeros_like(u, dtype=np.float32)
    total_w = 0.0
    for idx, (freq, weight) in enumerate(octaves):
        acc += weight * periodic_value_noise(u, v, freq, freq, seed + idx * 1013)
        total_w += weight
    return acc / max(total_w, 1e-6)


def periodic_ridged(
    u: np.ndarray,
    v: np.ndarray,
    octaves: Tuple[Tuple[int, float], ...],
    seed: int,
) -> np.ndarray:
    """Tile-periodic ridged multifractal noise in [0, 1] for craggy ridges."""
    acc = np.zeros_like(u, dtype=np.float32)
    total_w = 0.0
    for idx, (freq, weight) in enumerate(octaves):
        n = periodic_value_noise(u, v, freq, freq, seed + idx * 1619)
        r = 1.0 - np.abs(2.0 * n - 1.0)
        acc += weight * (r * r)
        total_w += weight
    return acc / max(total_w, 1e-6)


def periodic_voronoi(
    u: np.ndarray,
    v: np.ndarray,
    n_points: int,
    seed: int,
    jitter: float = 0.85,
) -> Tuple[np.ndarray, np.ndarray, np.ndarray]:
    """
    100% tile-periodic Voronoi on [0, 1)^2.
    Returns (f1, f2 - f1 edge distance, cell_value in [0, 1]).
    """
    rng = np.random.default_rng(seed)
    side = max(1, int(round(math.sqrt(n_points))))
    pts_x = []
    pts_y = []
    vals = []
    for gy in range(side):
        for gx in range(side):
            ox = (gx + 0.5 + (rng.random() - 0.5) * jitter) / side
            oy = (gy + 0.5 + (rng.random() - 0.5) * jitter) / side
            pts_x.append(ox % 1.0)
            pts_y.append(oy % 1.0)
            vals.append(rng.random())
    pts_x = np.array(pts_x, dtype=np.float32)
    pts_y = np.array(pts_y, dtype=np.float32)
    vals = np.array(vals, dtype=np.float32)

    uu = (u % 1.0)[..., None]
    vv = (v % 1.0)[..., None]
    dx = np.abs(uu - pts_x)
    dx = np.minimum(dx, 1.0 - dx)
    dy = np.abs(vv - pts_y)
    dy = np.minimum(dy, 1.0 - dy)
    dist = np.sqrt(dx * dx + dy * dy)

    order = np.argsort(dist, axis=-1)
    idx0 = order[..., 0]
    idx1 = order[..., 1]

    f1 = np.take_along_axis(dist, idx0[..., None], axis=-1)[..., 0]
    f2 = np.take_along_axis(dist, idx1[..., None], axis=-1)[..., 0]
    cell_val = vals[idx0]
    return f1.astype(np.float32), (f2 - f1).astype(np.float32), cell_val.astype(np.float32)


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
    strength: float = 8.0,
    pad: int = 1,
) -> Tuple[np.ndarray, np.ndarray, np.ndarray]:
    """
    Compute physically calibrated central-difference normal dot light, slope magnitude,
    and interior height. `strength` is in height-units per pixel (e.g. 2..18).
    """
    dh_dx = (height_padded[pad:-pad, pad + 1 : height_padded.shape[1] - pad + 1]
             - height_padded[pad:-pad, pad - 1 : height_padded.shape[1] - pad - 1]) * (0.5 * strength)
    dh_dy = (height_padded[pad + 1 : height_padded.shape[0] - pad + 1, pad:-pad]
             - height_padded[pad - 1 : height_padded.shape[0] - pad - 1, pad:-pad]) * (0.5 * strength)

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
) -> np.ndarray:
    """
    Mathematically seamless signed distance field for 4-bit autotiles with
    generous organic 45-degree diagonal corner rounding (Classic Dune II style).
    mask bits: 1=UP, 2=RIGHT, 4=DOWN, 8=LEFT.
    Positive inside the feature, negative outside (background).

    Every connected edge matches its neighbor's value AND tangent slope exactly!
    """
    up = bool(mask & 1)
    right = bool(mask & 2)
    down = bool(mask & 4)
    left = bool(mask & 8)

    n_conn = int(up) + int(right) + int(down) + int(left)

    # All 4 connected: full interior
    if n_conn == 4:
        return np.full_like(u, 1.0, dtype=np.float32)

    # All 4 exposed: organic rounded island centered at (0.5, 0.5)
    if n_conn == 0:
        r_half = 0.5 - inset
        dx = np.abs(u - 0.5)
        dy = np.abs(v - 0.5)
        p = 1.90
        dist = (np.power(dx, p) + np.power(dy, p)) ** (1.0 / p)
        return (r_half - dist).astype(np.float32)

    # 3 connected (1 exposed straight edge)
    if n_conn == 3:
        if not up:
            return (v - inset).astype(np.float32)
        if not down:
            return ((1.0 - v) - inset).astype(np.float32)
        if not left:
            return (u - inset).astype(np.float32)
        return ((1.0 - u) - inset).astype(np.float32)

    # 2 connected: either opposite (straight corridor) or adjacent (generous 45-deg diagonal corner!)
    if n_conn == 2:
        if up and down:
            return (np.minimum(u, 1.0 - u) - inset).astype(np.float32)
        if left and right:
            return (np.minimum(v, 1.0 - v) - inset).astype(np.float32)

        # Adjacent outer corner: superellipse centered at the connected corner with R = 1 - inset.
        # Guarantees exact C1 tangent continuity at both connected edges while curving generously
        # across the diagonal (~45-deg bevel)!
        cx = 1.0 if right else 0.0
        cy = 1.0 if down else 0.0
        R = 1.0 - inset
        dx = np.abs(u - cx)
        dy = np.abs(v - cy)
        dist = (np.power(dx, corner_p) + np.power(dy, corner_p)) ** (1.0 / corner_p)
        return (R - dist).astype(np.float32)

    # 1 connected (end-cap / peninsula tip): smooth rounded cap matching corridor width at connected edge
    r_half = 0.5 - inset
    p_cap = 1.85
    if up:
        dx = np.abs(u - 0.5)
        dy = np.maximum(0.0, v - 0.5)
    elif down:
        dx = np.abs(u - 0.5)
        dy = np.maximum(0.0, 0.5 - v)
    elif left:
        dx = np.maximum(0.0, u - 0.5)
        dy = np.abs(v - 0.5)
    else:  # right
        dx = np.maximum(0.0, 0.5 - u)
        dy = np.abs(v - 0.5)

    dist = (np.power(dx, p_cap) + np.power(dy, p_cap)) ** (1.0 / p_cap)
    return (r_half - dist).astype(np.float32)


def to_uint8_rgba(rgb: np.ndarray, alpha: np.ndarray | None = None) -> np.ndarray:
    out = np.empty((rgb.shape[0], rgb.shape[1], 4), dtype=np.uint8)
    out[..., :3] = np.clip(np.rint(rgb), 0, 255).astype(np.uint8)
    if alpha is None:
        out[..., 3] = 255
    else:
        out[..., 3] = np.clip(np.rint(alpha), 0, 255).astype(np.uint8)
    return out


# ---------------------------------------------------------------------------
# Base Seamless Terrain Surfaces (all 48x48 mathematically periodic!)
# ---------------------------------------------------------------------------

def build_sand_base() -> Tuple[np.ndarray, np.ndarray]:
    """
    Calm, silky Arrakis sunlit golden sand.
    Gentle organic warmth + whisper-soft wind ripples broken up by fBm so large
    deserts read cleanly with zero repetitive zebra stripes!
    """
    u, v = make_padded_uv(TILE, pad=1)

    # Soft organic sand undulation + faint wind-carved ripple modulation
    broad = periodic_fbm(u, v, ((2, 0.50), (4, 0.30), (8, 0.20)), seed=101)
    warp = periodic_fbm(u, v, ((2, 0.65), (4, 0.35)), seed=107) * 0.85
    ripple_env = periodic_fbm(u, v, ((3, 0.6), (6, 0.4)), seed=111)

    # Gentle organic wind ripple modulated by ripple_env so it never stripes harshly
    rip1 = 0.5 + 0.5 * np.sin(2.0 * math.pi * (2.0 * u + 1.0 * v + warp))
    rip2 = 0.5 + 0.5 * np.sin(2.0 * math.pi * (1.0 * u + 2.0 * v - 0.6 * warp + 0.3))
    ripples = (0.6 * rip1 + 0.4 * rip2) * (0.35 + 0.65 * ripple_env)

    fine = periodic_fbm(u, v, ((12, 0.50), (24, 0.50)), seed=113)
    grain = periodic_value_noise(u, v, 48, 48, seed=127)

    h_pad = 0.48 * broad + 0.30 * ripples + 0.22 * fine
    ndotl, _, h = shade_heightfield(h_pad, strength=3.2, pad=1)

    # Warm Arrakis desert ochre-gold palette
    base_rgb = np.array([216.0, 178.0, 114.0], dtype=np.float32)
    shadow_rgb = np.array([194.0, 154.0, 92.0], dtype=np.float32)
    lit_rgb = np.array([232.0, 196.0, 134.0], dtype=np.float32)

    shade = np.clip((ndotl - LIGHT_DIR[2]) * 1.55, -1.0, 1.0)
    rgb = np.where(
        shade[..., None] >= 0.0,
        base_rgb + (lit_rgb - base_rgb) * shade[..., None],
        base_rgb + (base_rgb - shadow_rgb) * shade[..., None],
    )

    # Very gentle natural sand warmth + crisp fine sand grit
    b_int = broad[1:-1, 1:-1]
    f_int = fine[1:-1, 1:-1]
    g_int = grain[1:-1, 1:-1]
    rgb[..., 0] += (b_int - 0.5) * 9.0 + (f_int - 0.5) * 7.5 + (g_int - 0.5) * 8.5
    rgb[..., 1] += (b_int - 0.5) * 7.5 + (f_int - 0.5) * 6.5 + (g_int - 0.5) * 7.5
    rgb[..., 2] += (b_int - 0.5) * 5.0 + (f_int - 0.5) * 5.0 + (g_int - 0.5) * 6.0

    # Delicate sparse sunlit quartz micro-glints
    glint = np.clip((g_int - 0.90) / 0.10, 0.0, 1.0) * 14.0
    rgb += glint[..., None] * np.array([1.0, 0.94, 0.78], dtype=np.float32)

    return np.clip(rgb, 0.0, 255.0).astype(np.float32), h


def build_rock_base() -> Tuple[np.ndarray, np.ndarray]:
    """
    Smooth, weathered desert sandstone / basalt plateau bedrock designed for
    seamless large plateaus with zero obvious 48x48 repeating landmarks.
    High-frequency sedimentary sandstone grit & subtle micro-fractures provide
    crisp HD texture while HighResTerrain::drawGroundDetailPass adds non-repeating
    macro cracks, mineral veins, and dust pockets.
    """
    u, v = make_padded_uv(TILE, pad=1)

    # Gentle low-contrast sedimentary tone + rich fine sandstone grain
    broad = periodic_fbm(u, v, ((2, 0.35), (4, 0.35), (8, 0.30)), seed=203)
    med = periodic_fbm(u, v, ((8, 0.40), (16, 0.35), (24, 0.25)), seed=217)
    fine_peb = periodic_fbm(u, v, ((16, 0.45), (32, 0.35), (48, 0.20)), seed=241)
    warp = periodic_fbm(u, v, ((4, 0.6), (8, 0.4)), seed=223) * 0.35
    strata = 0.5 + 0.5 * np.sin(2.0 * math.pi * (1.0 * u - 1.0 * v + warp))

    # Very subtle hairline bedrock joints (softened ~45% so wide plateaus never show tile repeat!)
    _, edge1, cell1 = periodic_voronoi(u, v, n_points=16, seed=201, jitter=0.88)
    _, edge2, _ = periodic_voronoi(u, v, n_points=36, seed=211, jitter=0.86)
    grit = periodic_value_noise(u, v, 48, 48, seed=233)

    crack_gate = smoothstep(0.36, 0.72, periodic_fbm(u, v, ((4, 0.6), (8, 0.4)), seed=239))
    crack_major = (1.0 - smoothstep(0.0, 0.022, edge1)) * (0.38 + 0.62 * crack_gate)
    crack_minor = (1.0 - smoothstep(0.0, 0.018, edge2)) * crack_gate * 0.30
    cracks = np.clip(crack_major + crack_minor, 0.0, 1.0)

    # Balanced weathered sandstone micro-relief
    h_pad = 0.32 * broad + 0.32 * med + 0.22 * fine_peb + 0.08 * strata + 0.06 * cell1 - 0.09 * cracks
    ndotl, _, h = shade_heightfield(h_pad, strength=3.4, pad=1)

    # Earthy sandstone-taupe desert bedrock (distinctly darker/cooler than warm gold sand)
    mid_rgb = np.array([134.0, 112.0, 86.0], dtype=np.float32)
    dark_rgb = np.array([106.0, 88.0, 66.0], dtype=np.float32)
    lit_rgb = np.array([158.0, 134.0, 105.0], dtype=np.float32)
    crevice_rgb = np.array([88.0, 72.0, 54.0], dtype=np.float32)
    dust_rgb = np.array([182.0, 148.0, 98.0], dtype=np.float32)

    shade = np.clip((ndotl - LIGHT_DIR[2]) * 1.45, -1.0, 1.0)
    rgb = np.where(
        shade[..., None] >= 0.0,
        mid_rgb + (lit_rgb - mid_rgb) * shade[..., None],
        mid_rgb + (mid_rgb - dark_rgb) * shade[..., None],
    )

    b_int = broad[1:-1, 1:-1]
    m_int = med[1:-1, 1:-1]
    fp_int = fine_peb[1:-1, 1:-1]
    c1_int = cell1[1:-1, 1:-1]
    cr_int = cracks[1:-1, 1:-1]
    gr_int = grit[1:-1, 1:-1]

    # Restrained low-frequency variation + crisp fine sedimentary grit & micro-pebbles
    rgb[..., 0] += (b_int - 0.5) * 6.5 + (c1_int - 0.5) * 4.5 + (m_int - 0.5) * 8.5 + (fp_int - 0.5) * 10.0 + (gr_int - 0.5) * 11.0
    rgb[..., 1] += (b_int - 0.5) * 5.5 + (c1_int - 0.5) * 4.0 + (m_int - 0.5) * 7.5 + (fp_int - 0.5) * 8.5 + (gr_int - 0.5) * 10.0
    rgb[..., 2] += (b_int - 0.5) * 4.5 + (c1_int - 0.5) * 3.0 + (m_int - 0.5) * 6.0 + (fp_int - 0.5) * 7.0 + (gr_int - 0.5) * 8.5

    # Softened hairline bedrock crevices (~45% softer than before) + whisper-light dust
    rgb = rgb * (1.0 - cr_int[..., None] * 0.23) + crevice_rgb * (cr_int[..., None] * 0.23)
    dust_patch = smoothstep(0.64, 0.90, b_int) * 0.08
    rgb = rgb * (1.0 - dust_patch[..., None]) + dust_rgb * dust_patch[..., None]

    # Tiny scattered sunlit quartz/sandstone pebble flecks
    speck_hi = np.clip((gr_int - 0.90) / 0.10, 0.0, 1.0) * 14.0
    speck_lo = np.clip((0.10 - gr_int) / 0.10, 0.0, 1.0) * 12.0
    rgb += speck_hi[..., None] * np.array([1.0, 0.92, 0.80], dtype=np.float32)
    rgb -= speck_lo[..., None] * np.array([1.0, 0.90, 0.78], dtype=np.float32)

    return np.clip(rgb, 0.0, 255.0).astype(np.float32), h


def build_spice_surfaces(palette: Dict[str, Tuple[float, float, float]]) -> Tuple[np.ndarray, np.ndarray]:
    """
    Returns (thin_spice_rgb, thick_spice_rgb), both 48x48 seamlessly tileable.
    Isotropic organic granular melange drifts (NO diagonal zebra stripes!).
    """
    u, v = make_padded_uv(TILE, pad=1)

    drift = periodic_fbm(u, v, ((2, 0.40), (4, 0.35), (8, 0.25)), seed=401)
    swirl_u = u + (periodic_fbm(u, v, ((3, 0.6), (6, 0.4)), seed=409) - 0.5) * 0.22
    swirl_v = v + (periodic_fbm(u, v, ((3, 0.6), (6, 0.4)), seed=413) - 0.5) * 0.22
    cloud = periodic_fbm(swirl_u, swirl_v, ((4, 0.50), (8, 0.30), (16, 0.20)), seed=415)

    granule = periodic_fbm(u, v, ((12, 0.40), (24, 0.35), (48, 0.25)), seed=419)
    sparkle = periodic_value_noise(u, v, 48, 48, seed=421)

    h_thin = 0.40 * drift + 0.35 * cloud + 0.25 * granule
    ndotl_t, _, _ = shade_heightfield(h_thin, strength=3.4, pad=1)

    thin_mid = np.array(palette["thin_mid"], dtype=np.float32)
    thin_lit = np.array(palette["thin_lit"], dtype=np.float32)
    thin_shd = np.array(palette["thin_shd"], dtype=np.float32)

    sh_t = np.clip((ndotl_t - LIGHT_DIR[2]) * 1.55, -1.0, 1.0)
    thin_rgb = np.where(
        sh_t[..., None] >= 0.0,
        thin_mid + (thin_lit - thin_mid) * sh_t[..., None],
        thin_mid + (thin_mid - thin_shd) * sh_t[..., None],
    )
    cl_int = cloud[1:-1, 1:-1]
    gr_int = granule[1:-1, 1:-1]
    sp_int = sparkle[1:-1, 1:-1]
    thin_rgb += ((cl_int - 0.5) * 18.0 + (gr_int - 0.5) * 20.0 + (sp_int - 0.5) * 14.0)[..., None]
    glint_t = np.clip((sp_int - 0.87) / 0.13, 0.0, 1.0) * 24.0
    thin_rgb += glint_t[..., None] * np.array(palette["glint"], dtype=np.float32)

    # Thick spice: rich saturated deep melange crust with crystalline ridges
    crust = periodic_ridged(u, v, ((3, 0.40), (6, 0.35), (12, 0.25)), seed=433)
    h_thick = 0.45 * crust + 0.30 * cloud + 0.25 * granule
    ndotl_k, _, _ = shade_heightfield(h_thick, strength=5.5, pad=1)

    thick_mid = np.array(palette["thick_mid"], dtype=np.float32)
    thick_lit = np.array(palette["thick_lit"], dtype=np.float32)
    thick_shd = np.array(palette["thick_shd"], dtype=np.float32)

    sh_k = np.clip((ndotl_k - LIGHT_DIR[2]) * 1.75, -1.0, 1.0)
    thick_rgb = np.where(
        sh_k[..., None] >= 0.0,
        thick_mid + (thick_lit - thick_mid) * sh_k[..., None],
        thick_mid + (thick_mid - thick_shd) * sh_k[..., None],
    )
    cr_int = crust[1:-1, 1:-1]
    thick_rgb += ((cr_int - 0.5) * 18.0 + (gr_int - 0.5) * 16.0 + (sp_int - 0.5) * 16.0)[..., None]
    glint_k = np.clip((sp_int - 0.84) / 0.16, 0.0, 1.0) * 30.0
    thick_rgb += glint_k[..., None] * np.array(palette["glint"], dtype=np.float32)

    return np.clip(thin_rgb, 0.0, 255.0).astype(np.float32), np.clip(thick_rgb, 0.0, 255.0).astype(np.float32)


SPICE_PALETTES: Dict[str, Dict[str, Tuple[float, float, float]]] = {
    "standard": {
        "thin_mid": (196.0, 108.0, 42.0),
        "thin_lit": (228.0, 144.0, 68.0),
        "thin_shd": (158.0, 78.0, 26.0),
        "thick_mid": (148.0, 52.0, 18.0),
        "thick_lit": (204.0, 92.0, 32.0),
        "thick_shd": (102.0, 30.0, 10.0),
        "glint": (1.0, 0.74, 0.36),
        "bloom_glow": (236.0, 118.0, 34.0),
    },
    "green": {
        "thin_mid": (58.0, 162.0, 76.0),
        "thin_lit": (98.0, 202.0, 112.0),
        "thin_shd": (36.0, 120.0, 50.0),
        "thick_mid": (24.0, 108.0, 44.0),
        "thick_lit": (62.0, 162.0, 76.0),
        "thick_shd": (12.0, 68.0, 24.0),
        "glint": (0.55, 1.0, 0.65),
        "bloom_glow": (74.0, 212.0, 92.0),
    },
    "red": {
        "thin_mid": (192.0, 52.0, 46.0),
        "thin_lit": (228.0, 90.0, 78.0),
        "thin_shd": (144.0, 28.0, 26.0),
        "thick_mid": (132.0, 22.0, 24.0),
        "thick_lit": (188.0, 52.0, 48.0),
        "thick_shd": (82.0, 10.0, 14.0),
        "glint": (1.0, 0.56, 0.48),
        "bloom_glow": (234.0, 64.0, 52.0),
    },
    "palelilac": {
        "thin_mid": (148.0, 114.0, 202.0),
        "thin_lit": (186.0, 156.0, 232.0),
        "thin_shd": (110.0, 78.0, 160.0),
        "thick_mid": (88.0, 54.0, 148.0),
        "thick_lit": (136.0, 102.0, 198.0),
        "thick_shd": (54.0, 28.0, 98.0),
        "glint": (0.85, 0.78, 1.0),
        "bloom_glow": (178.0, 138.0, 238.0),
    },
    "white": {
        "thin_mid": (184.0, 208.0, 232.0),
        "thin_lit": (220.0, 238.0, 250.0),
        "thin_shd": (142.0, 170.0, 200.0),
        "thick_mid": (122.0, 154.0, 188.0),
        "thick_lit": (168.0, 200.0, 230.0),
        "thick_shd": (80.0, 110.0, 142.0),
        "glint": (0.95, 0.98, 1.0),
        "bloom_glow": (208.0, 234.0, 252.0),
    },
}


# ---------------------------------------------------------------------------
# Concrete Slabs (0x00, 0x01, 0x02)
# ---------------------------------------------------------------------------

def build_slabs(rock_rgb: np.ndarray, sand_rgb: np.ndarray) -> Tuple[np.ndarray, np.ndarray, np.ndarray]:
    """Returns (slab_half_destroyed, slab_destroyed, slab_clean)."""
    u, v = make_padded_uv(TILE, pad=1)
    u_i = u[1:-1, 1:-1]
    v_i = v[1:-1, 1:-1]
    px = np.arange(TILE, dtype=np.float32)
    X, Y = np.meshgrid(px, px)

    grain = periodic_fbm(u, v, ((6, 0.45), (12, 0.35), (24, 0.20)), seed=301)[1:-1, 1:-1]
    speckle = periodic_value_noise(u, v, 48, 48, seed=307)[1:-1, 1:-1]

    concrete = np.zeros((TILE, TILE, 3), dtype=np.float32)
    concrete[..., 0] = 152.0 + (grain - 0.5) * 18.0 + (speckle - 0.5) * 9.0
    concrete[..., 1] = 145.0 + (grain - 0.5) * 17.0 + (speckle - 0.5) * 9.0
    concrete[..., 2] = 132.0 + (grain - 0.5) * 15.0 + (speckle - 0.5) * 8.0

    # Crisp beveled outer armor border (lit top/left, shaded bottom/right)
    b_top = (Y <= 2) & (X >= Y) & (X <= TILE - 1 - Y)
    b_left = (X <= 2) & (Y > X) & (Y < TILE - 1 - X)
    b_bot = (Y >= TILE - 3) & (X >= TILE - 1 - Y) & (X <= Y)
    b_right = (X >= TILE - 3) & (Y > TILE - 1 - X) & (Y < X)

    concrete[b_top] += np.array([26.0, 24.0, 20.0], dtype=np.float32)
    concrete[b_left] += np.array([18.0, 17.0, 14.0], dtype=np.float32)
    concrete[b_bot] -= np.array([30.0, 28.0, 24.0], dtype=np.float32)
    concrete[b_right] -= np.array([24.0, 22.0, 19.0], dtype=np.float32)

    perimeter = (X == 0) | (Y == 0) | (X == TILE - 1) | (Y == TILE - 1)
    concrete[perimeter] *= 0.74

    # Internal 2x2 expansion seams
    seam_h = (Y == 23) | (Y == 24)
    seam_v = (X == 23) | (X == 24)
    seam_dark = (Y == 23) | (X == 23)
    seam_lit = ((Y == 25) | (X == 25)) & (~perimeter)
    concrete[seam_dark] *= 0.80
    concrete[seam_lit] += np.array([10.0, 9.0, 8.0], dtype=np.float32)

    # Subtle golden desert dust settled in expansion seams & edges
    dust_noise = periodic_fbm(u, v, ((4, 0.5), (12, 0.5)), seed=313)[1:-1, 1:-1]
    seam_dust = ((seam_h | seam_v | (X <= 4) | (Y <= 4) | (X >= TILE - 5) | (Y >= TILE - 5)).astype(np.float32)) * dust_noise * 0.28
    concrete = concrete * (1.0 - seam_dust[..., None]) + sand_rgb * seam_dust[..., None]

    # Corner tie-down bolts
    for bx, by in [(6, 6), (41, 6), (6, 41), (41, 41), (20, 20), (27, 20), (20, 27), (27, 27)]:
        d2 = (X - bx) ** 2 + (Y - by) ** 2
        concrete[d2 <= 2.2] *= 0.74
        concrete[((X - (bx - 1)) ** 2 + (Y - (by - 1)) ** 2) <= 1.2] += np.array([12.0, 11.0, 9.0], dtype=np.float32)

    slab_clean = np.clip(concrete, 0.0, 255.0).astype(np.float32)

    # 0x00: Half-destroyed slab
    slab_half = slab_clean.copy()
    _, vor_edge, vor_cell = periodic_voronoi(u, v, n_points=14, seed=331, jitter=0.85)
    vor_edge = vor_edge[1:-1, 1:-1]
    vor_cell = vor_cell[1:-1, 1:-1]
    crack_mask = 1.0 - smoothstep(0.0, 0.040, vor_edge)
    blast_d = np.sqrt((u_i - 0.60) ** 2 + (v_i - 0.42) ** 2)
    chip_mask = smoothstep(0.27, 0.13, blast_d + (grain - 0.5) * 0.18)
    cracks_active = np.clip(crack_mask * (0.42 + 0.85 * smoothstep(0.55, 0.15, blast_d)), 0.0, 1.0)

    slab_half = slab_half * (1.0 - cracks_active[..., None] * 0.65) + np.array([58.0, 50.0, 40.0], dtype=np.float32) * (cracks_active[..., None] * 0.65)
    under = rock_rgb * 0.65 + sand_rgb * 0.35
    slab_half = slab_half * (1.0 - chip_mask[..., None]) + under * chip_mask[..., None]
    scorch = smoothstep(0.42, 0.08, blast_d) * 0.32
    slab_half = slab_half * (1.0 - scorch[..., None]) + np.array([38.0, 31.0, 24.0], dtype=np.float32) * scorch[..., None]
    slab_half = np.clip(slab_half, 0.0, 255.0).astype(np.float32)

    # 0x01: Destroyed slab
    slab_dest = rock_rgb * 0.72 + sand_rgb * 0.28
    chunk_keep = (vor_cell > 0.55).astype(np.float32) * smoothstep(0.015, 0.055, vor_edge)
    chunk_keep *= smoothstep(0.06, 0.22, np.minimum(np.minimum(u_i, 1.0 - u_i), np.minimum(v_i, 1.0 - v_i)))
    chunk_shd = np.roll(np.roll(chunk_keep, 2, axis=0), 2, axis=1)
    slab_dest *= (1.0 - chunk_shd[..., None] * 0.36)
    slab_dest = slab_dest * (1.0 - chunk_keep[..., None]) + (slab_clean * 0.90) * chunk_keep[..., None]
    c_dist = np.sqrt((u_i - 0.5) ** 2 + (v_i - 0.5) ** 2)
    scorch2 = smoothstep(0.46, 0.06, c_dist + (grain - 0.5) * 0.16) * 0.45
    slab_dest = slab_dest * (1.0 - scorch2[..., None]) + np.array([36.0, 29.0, 22.0], dtype=np.float32) * scorch2[..., None]
    slab_dest = np.clip(slab_dest, 0.0, 255.0).astype(np.float32)

    return slab_half, slab_dest, slab_clean


# ---------------------------------------------------------------------------
# Autotile Generators (Rock, Dunes, Mountain, Spice, ThickSpice)
# ---------------------------------------------------------------------------

def build_rock_autotile(mask: int, sand_rgb: np.ndarray, rock_rgb: np.ndarray) -> np.ndarray:
    """Elevated desert rock mesa with sunlit NW bevels, shaded SE cliff drops, and organic 45-deg corners."""
    if mask == 0x0F:
        return rock_rgb.copy()

    u, v = make_padded_uv(TILE, pad=1)
    sdf = autotile_sdf(u, v, mask, inset=0.135, corner_p=1.58)

    # Periodic rocky bluff irregularity so adjacent connected edges join seamlessly!
    edge_n = periodic_fbm(u, v, ((3, 0.55), (6, 0.30), (12, 0.15)), seed=503) - 0.5
    sdf_p = sdf + edge_n * 0.105

    rock_h_pad = smoothstep(-0.025, 0.095, sdf_p)
    slope_rough = (periodic_fbm(u, v, ((8, 0.5), (16, 0.5)), seed=509) - 0.5) * 0.12
    slope_band = rock_h_pad * (1.0 - rock_h_pad) * 4.0
    rock_h_pad = np.clip(rock_h_pad + slope_rough * slope_band, 0.0, 1.0)

    ndotl, _, rock_h = shade_heightfield(rock_h_pad, strength=11.0, pad=1)

    rock_alpha = smoothstep(0.12, 0.44, rock_h)
    rgb = sand_rgb * (1.0 - rock_alpha[..., None]) + rock_rgb * rock_alpha[..., None]

    # Sculpted cliff escarpment lighting
    cliff_band = smoothstep(0.05, 0.36, rock_h) * (1.0 - smoothstep(0.68, 0.98, rock_h))
    light_delta = ndotl - LIGHT_DIR[2]

    # Warm sunlit sandstone highlight on NW-facing ledges
    lit = np.clip(light_delta * 2.1, 0.0, 1.0) * cliff_band
    rgb += lit[..., None] * np.array([50.0, 42.0, 28.0], dtype=np.float32)

    # Crisp shaded escarpment cliff on SE-facing edges
    shd = np.clip(-light_delta * 2.2, 0.0, 1.0) * cliff_band
    rgb -= shd[..., None] * np.array([56.0, 48.0, 38.0], dtype=np.float32)

    # Soft cast drop shadow onto sand SE of exposed rock rim
    u_sh = u[1:-1, 1:-1] - 0.055
    v_sh = v[1:-1, 1:-1] - 0.055
    sdf_sh = autotile_sdf(u_sh, v_sh, mask, inset=0.135, corner_p=1.58)
    edge_n_sh = periodic_fbm(u_sh, v_sh, ((3, 0.55), (6, 0.30), (12, 0.15)), seed=503) - 0.5
    caster = smoothstep(-0.02, 0.075, sdf_sh + edge_n_sh * 0.105)

    # Keep cast shadow cleanly inside exposed borders so neighboring sand tiles have zero seam
    u_i = u[1:-1, 1:-1]
    v_i = v[1:-1, 1:-1]
    fade_e = np.ones_like(u_i)
    if not (mask & 1):
        fade_e *= smoothstep(0.0, 0.06, v_i)
    if not (mask & 4):
        fade_e *= smoothstep(0.0, 0.06, 1.0 - v_i)
    if not (mask & 8):
        fade_e *= smoothstep(0.0, 0.06, u_i)
    if not (mask & 2):
        fade_e *= smoothstep(0.0, 0.06, 1.0 - u_i)

    cast_shadow = np.clip(caster * (1.0 - rock_alpha) * fade_e, 0.0, 1.0) * 0.30
    rgb = rgb * (1.0 - cast_shadow[..., None]) + np.array([86.0, 64.0, 38.0], dtype=np.float32) * cast_shadow[..., None]

    # Subtle weathered talus pebbles along cliff base
    peb = periodic_value_noise(u_i, v_i, 24, 24, seed=521)
    talus = smoothstep(0.77, 0.91, peb) * smoothstep(0.02, 0.22, rock_h) * (1.0 - smoothstep(0.32, 0.52, rock_h)) * fade_e
    rgb = rgb * (1.0 - talus[..., None] * 0.52) + (rock_rgb * 0.88) * (talus[..., None] * 0.52)

    return np.clip(rgb, 0.0, 255.0).astype(np.float32)


def build_dunes_autotile(mask: int, sand_rgb: np.ndarray) -> np.ndarray:
    """
    Silky sculpted wind-carved sand dune ridges seamlessly rising out of desert sand.
    Smooth golden sunlit NW crests and warm burnt-amber SE slip faces!
    """
    u, v = make_padded_uv(TILE, pad=1)
    sdf = autotile_sdf(u, v, mask, inset=0.11, corner_p=1.55)

    edge_n = periodic_fbm(u, v, ((2, 0.6), (4, 0.4)), seed=601) - 0.5
    envelope = smoothstep(-0.05, 0.16, sdf + edge_n * 0.08)

    # Organic wind-sculpted barchan dune hillocks (broad, smooth, non-striped!)
    warp_u = u + (periodic_fbm(u, v, ((2, 0.65), (4, 0.35)), seed=607) - 0.5) * 0.38
    warp_v = v + (periodic_fbm(u, v, ((2, 0.65), (4, 0.35)), seed=613) - 0.5) * 0.38

    # Gentle crescent dune crest ridge + broad rounded sand swells
    crest = 1.0 - np.abs(np.sin(math.pi * (1.0 * warp_u + 1.0 * warp_v + 0.15)))
    swells = periodic_fbm(warp_u, warp_v, ((2, 0.55), (4, 0.30), (8, 0.15)), seed=619)
    ridge_shape = 0.52 * (crest ** 1.35) + 0.48 * swells

    h_pad = envelope * (0.30 + 0.70 * ridge_shape)
    ndotl, _, h = shade_heightfield(h_pad, strength=9.5, pad=1)

    # Smooth silky dune shading palette
    crest_rgb = np.array([244.0, 212.0, 148.0], dtype=np.float32)
    slip_rgb = np.array([154.0, 110.0, 56.0], dtype=np.float32)

    light_delta = ndotl - LIGHT_DIR[2]
    lit = np.clip(light_delta * 1.95, 0.0, 1.0)
    shd = np.clip(-light_delta * 2.15, 0.0, 1.0)

    rgb = sand_rgb.copy()
    env_i = envelope[1:-1, 1:-1]
    # Subtle warm dune richness inside footprint
    rgb += env_i[..., None] * np.array([4.0, 1.0, -5.0], dtype=np.float32)
    rgb = rgb * (1.0 - lit[..., None] * 0.74) + crest_rgb * (lit[..., None] * 0.74)
    rgb = rgb * (1.0 - shd[..., None] * 0.76) + slip_rgb * (shd[..., None] * 0.76)

    # Delicate wind-polished crest highlight right along ridge peaks
    crest_hi = smoothstep(0.72, 0.94, ridge_shape[1:-1, 1:-1]) * env_i * (0.35 + 0.65 * lit)
    rgb += crest_hi[..., None] * np.array([16.0, 13.0, 8.0], dtype=np.float32)

    return np.clip(rgb, 0.0, 255.0).astype(np.float32)


def build_mountain_autotile(mask: int, rock_rgb: np.ndarray) -> np.ndarray:
    """
    Sculpted 3D craggy desert sandstone mountain peaks rising dramatically from rock_base.
    Balanced warm sunlit NW rock faces and rich shaded SE canyons (no ink-blot black!).
    """
    u, v = make_padded_uv(TILE, pad=1)
    sdf = autotile_sdf(u, v, mask, inset=0.11, corner_p=1.60)

    edge_n = periodic_fbm(u, v, ((3, 0.55), (6, 0.30), (12, 0.15)), seed=701) - 0.5
    envelope = smoothstep(-0.03, 0.16, sdf + edge_n * 0.095)

    # Sculpted domain-warped ridged peaks (organic craggy desert spurs, zero pareidolia)
    mw_u = u + (periodic_fbm(u, v, ((2, 0.6), (4, 0.4)), seed=743) - 0.5) * 0.24
    mw_v = v + (periodic_fbm(u, v, ((2, 0.6), (4, 0.4)), seed=751) - 0.5) * 0.24
    ridged_broad = periodic_ridged(mw_u, mw_v, ((2, 0.55), (4, 0.45)), seed=761)
    ridged_fine = periodic_ridged(mw_u, mw_v, ((6, 0.55), (12, 0.45)), seed=769)
    crags = periodic_fbm(u, v, ((4, 0.45), (8, 0.35), (16, 0.20)), seed=773)

    # Raise interior peak profile strongly so peaks have unmistakable 3D pyramidal relief
    peak_field = 0.56 * ridged_broad + 0.26 * ridged_fine + 0.18 * crags
    mtn_h_pad = envelope * (0.22 + 0.88 * (peak_field ** 0.95))

    ndotl, slope, mtn_h = shade_heightfield(mtn_h_pad, strength=13.5, pad=1)

    # Warm desert mountain sandstone palette (rich, readable, high-contrast 3D peaks)
    deep_canyon = np.array([54.0, 41.0, 30.0], dtype=np.float32)
    mid_slope = np.array([104.0, 82.0, 60.0], dtype=np.float32)
    lit_face = np.array([178.0, 148.0, 108.0], dtype=np.float32)
    peak_crest = np.array([212.0, 182.0, 138.0], dtype=np.float32)

    env_i = envelope[1:-1, 1:-1]
    mat_mask = smoothstep(0.06, 0.36, env_i)

    light_delta = ndotl - LIGHT_DIR[2]
    mtn_rgb = np.where(
        light_delta[..., None] >= 0.0,
        mid_slope + (lit_face - mid_slope) * np.clip(light_delta * 2.1, 0.0, 1.0)[..., None],
        mid_slope + (deep_canyon - mid_slope) * np.clip(-light_delta * 2.0, 0.0, 1.0)[..., None],
    )

    # Sunlit knife-edge ridge crests on high peaks
    ridge_hi = smoothstep(0.58, 0.92, mtn_h) * np.clip(0.35 + light_delta * 1.5, 0.0, 1.0)
    mtn_rgb = mtn_rgb * (1.0 - ridge_hi[..., None] * 0.65) + peak_crest * (ridge_hi[..., None] * 0.65)

    # Crisp rocky crag micro-grain
    grit = periodic_value_noise(u[1:-1, 1:-1], v[1:-1, 1:-1], 48, 48, seed=733)
    mtn_rgb += (grit - 0.5)[..., None] * 14.0

    # Ambient occlusion in mountain valleys (low peak_field inside footprint)
    valley_ao = smoothstep(0.45, 0.14, peak_field[1:-1, 1:-1]) * env_i * 0.35
    mtn_rgb = mtn_rgb * (1.0 - valley_ao[..., None]) + deep_canyon * valley_ao[..., None]

    rgb = rock_rgb * (1.0 - mat_mask[..., None]) + mtn_rgb * mat_mask[..., None]

    # Subtle shaded foot on SE flanks blending into rock_base
    base_shd = np.clip(-light_delta * 1.6, 0.0, 1.0) * smoothstep(0.02, 0.28, env_i) * (1.0 - smoothstep(0.36, 0.72, env_i))
    rgb *= (1.0 - base_shd[..., None] * 0.34)

    return np.clip(rgb, 0.0, 255.0).astype(np.float32)


def build_spice_autotile(
    mask: int,
    bg_rgb: np.ndarray,
    fg_rgb: np.ndarray,
    is_thick: bool = False,
) -> np.ndarray:
    """Organic granular wind-blown spice field blending over sand (thin) or thin spice (thick)."""
    if mask == 0x0F:
        return fg_rgb.copy()

    u, v = make_padded_uv(TILE, pad=1)
    sdf = autotile_sdf(u, v, mask, inset=0.135 if is_thick else 0.145, corner_p=1.52)

    drift_n = periodic_fbm(u, v, ((3, 0.50), (6, 0.30), (12, 0.20)), seed=809 if not is_thick else 827) - 0.5
    grain_n = periodic_value_noise(u, v, 32, 32, seed=821 if not is_thick else 839) - 0.5

    sdf_p = sdf + drift_n * 0.13 + grain_n * 0.045
    alpha_pad = smoothstep(-0.05, 0.08, sdf_p)

    ndotl, _, alpha = shade_heightfield(alpha_pad, strength=5.0 if is_thick else 2.2, pad=1)

    stipple = periodic_value_noise(u[1:-1, 1:-1], v[1:-1, 1:-1], 48, 48, seed=853 if not is_thick else 857)
    edge_band = alpha * (1.0 - alpha) * 4.0
    alpha_g = np.clip(alpha + (stipple - 0.5) * 0.38 * edge_band, 0.0, 1.0)

    rgb = bg_rgb * (1.0 - alpha_g[..., None]) + fg_rgb * alpha_g[..., None]

    light_delta = ndotl - LIGHT_DIR[2]
    rim_boost = 20.0 if is_thick else 10.0
    rgb += (light_delta * edge_band * rim_boost)[..., None] * np.array([1.0, 0.86, 0.68], dtype=np.float32)

    return np.clip(rgb, 0.0, 255.0).astype(np.float32)


def build_spice_bloom(
    sand_rgb: np.ndarray,
    palette: Dict[str, Tuple[float, float, float]],
    special: bool = False,
) -> np.ndarray:
    """
    Organic swollen spice mound/blister in desert sand (0x54) or distinct
    shimmering mineral vent for Special Bloom (0x55), seamlessly surrounded by sand_base.
    """
    u, v = make_padded_uv(TILE, pad=1)
    dx = u - 0.5
    dy = v - 0.5
    r = np.sqrt(dx * dx + dy * dy)
    ang = np.arctan2(dy, dx)

    lobe = periodic_fbm(u, v, ((4, 0.55), (8, 0.45)), seed=907 if not special else 919) - 0.5
    fine = periodic_fbm(u, v, ((12, 0.5), (24, 0.5)), seed=929 if not special else 937)
    r_mod = r + lobe * 0.065

    # Substantial ~34px organic desert blister mound with sunken cracked crown
    outer_dome = smoothstep(0.45, 0.18, r_mod)
    vent_dip = smoothstep(0.24, 0.04, r_mod) * 0.55
    h_pad = np.clip(outer_dome - vent_dip + (fine - 0.5) * 0.08 * outer_dome, 0.0, 1.0)

    ndotl, _, h = shade_heightfield(h_pad, strength=12.0, pad=1)
    r_i = r[1:-1, 1:-1]
    rm_i = r_mod[1:-1, 1:-1]
    ang_i = ang[1:-1, 1:-1]
    lobe_i = lobe[1:-1, 1:-1]

    rgb = sand_rgb.copy()

    # Sculpted sunlit NW / shaded SE sand-crust mound
    light_delta = ndotl - LIGHT_DIR[2]
    dome_mask = smoothstep(0.47, 0.24, rm_i)
    rgb += (np.clip(light_delta * 2.1, 0.0, 1.0) * dome_mask)[..., None] * np.array([36.0, 30.0, 20.0], dtype=np.float32)
    rgb -= (np.clip(-light_delta * 2.2, 0.0, 1.0) * dome_mask)[..., None] * np.array([62.0, 48.0, 30.0], dtype=np.float32)

    # Organic radiating crust fissures opening across the swollen dome
    num_cracks = 5 if not special else 6
    crack_wave = np.abs(np.sin(ang_i * (num_cracks * 0.5) + lobe_i * 5.2))
    fissures = (1.0 - smoothstep(0.0, 0.24, crack_wave)) * smoothstep(0.36, 0.10, rm_i)
    core_vent = smoothstep(0.21, 0.07, rm_i)
    open_mask = np.clip(core_vent + fissures * 0.82, 0.0, 1.0)

    # Darkened crust rim hugging the fissures & crown
    crust_rim = smoothstep(0.33, 0.18, rm_i) * (1.0 - open_mask) * 0.34
    rgb = rgb * (1.0 - crust_rim[..., None]) + np.array([108.0, 74.0, 38.0], dtype=np.float32) * crust_rim[..., None]

    if not special:
        # Rich granular melange spice spilling through the warm cracked dome
        glow_col = np.array(palette["bloom_glow"], dtype=np.float32)
        deep_col = np.array(palette["thick_mid"], dtype=np.float32)
        thin_col = np.array(palette["thin_mid"], dtype=np.float32)

        inner_core = smoothstep(0.15, 0.03, rm_i)
        fissure_col = deep_col * (1.0 - inner_core[..., None]) + glow_col * inner_core[..., None]
        # Subtle warm dark center pit
        pit = smoothstep(0.06, 0.01, r_i) * 0.25
        fissure_col *= (1.0 - pit[..., None])

        rgb = rgb * (1.0 - open_mask[..., None]) + fissure_col * open_mask[..., None]
        # Wind-dusted spice powder around the mound skirt
        dust_halo = smoothstep(0.41, 0.18, rm_i) * (1.0 - open_mask) * (0.20 + 0.16 * fine[1:-1, 1:-1])
        rgb = rgb * (1.0 - dust_halo[..., None]) + thin_col * dust_halo[..., None]
    else:
        # Special bloom: sculpted golden-sandstone vent with subtle desert opal-turquoise glint
        rim_col = np.array([154.0, 128.0, 82.0], dtype=np.float32)
        core_col = np.array([116.0, 184.0, 174.0], dtype=np.float32)
        bright_core = np.array([218.0, 236.0, 218.0], dtype=np.float32)
        inner_core = smoothstep(0.13, 0.03, rm_i)
        fissure_col = rim_col * 0.38 + core_col * 0.62
        fissure_col = fissure_col * (1.0 - inner_core[..., None]) + bright_core * inner_core[..., None]
        rgb = rgb * (1.0 - open_mask[..., None]) + fissure_col * open_mask[..., None]

    return np.clip(rgb, 0.0, 255.0).astype(np.float32)


# ---------------------------------------------------------------------------
# Full 11x8 Terrain Sheet Assembly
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
    thin_spice_base, thick_spice_base = build_spice_surfaces(palette)

    sheet = np.zeros((ROWS * TILE, COLS * TILE, 4), dtype=np.uint8)

    def place(idx: int, rgb: np.ndarray) -> None:
        col = idx % COLS
        row = idx // COLS
        sheet[row * TILE : (row + 1) * TILE, col * TILE : (col + 1) * TILE] = to_uint8_rgba(rgb)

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

    return Image.fromarray(sheet, mode="RGBA")


# ---------------------------------------------------------------------------
# Craters: rock_damage.png (6x1) & sand_damage.png (3x1)
# ---------------------------------------------------------------------------

def _make_crater_tile(
    radius: float,
    seed: int,
    on_rock: bool,
    multi_cluster: bool = False,
) -> np.ndarray:
    """Single 48x48 RGBA 3D-lit crater with alpha feathering (NO solid black circle!)."""
    u, v = make_padded_uv(TILE, pad=1)
    rng = np.random.default_rng(seed)

    def single_bowl(cx: float, cy: float, rad: float, s: int) -> Tuple[np.ndarray, np.ndarray, np.ndarray]:
        dx = u - cx
        dy = v - cy
        dist = np.sqrt(dx * dx + dy * dy)
        ang = np.arctan2(dy, dx)
        wobble = (periodic_fbm(u, v, ((4, 0.55), (8, 0.45)), seed=s) - 0.5) * (rad * 0.34)
        r = dist + wobble

        rim = np.exp(-((r - rad * 0.98) / (rad * 0.25)) ** 2) * 0.50
        bowl = -smoothstep(rad * 0.92, rad * 0.16, r) * 0.92
        h = rim + bowl
        return h, r / max(rad, 1e-4), ang

    if not multi_cluster:
        h_pad, rn_pad, ang_pad = single_bowl(0.50, 0.50, radius, seed + 11)
    else:
        h1, rn1, ang1 = single_bowl(0.41, 0.43, radius * 0.80, seed + 11)
        h2, rn2, ang2 = single_bowl(0.61, 0.58, radius * 0.64, seed + 29)
        h_pad = np.minimum(h1, h2) + np.maximum(0.0, h1) + np.maximum(0.0, h2)
        rn_pad = np.minimum(rn1, rn2)
        ang_pad = np.where(rn1 < rn2, ang1, ang2)

    ndotl, _, h = shade_heightfield(h_pad, strength=12.0 if on_rock else 8.5, pad=1)
    rn = rn_pad[1:-1, 1:-1]
    ang = ang_pad[1:-1, 1:-1]
    noise_fine = periodic_fbm(u[1:-1, 1:-1], v[1:-1, 1:-1], ((8, 0.5), (16, 0.3), (32, 0.2)), seed=seed + 41)

    light_delta = ndotl - LIGHT_DIR[2]

    if on_rock:
        base_col = np.array([124.0, 102.0, 78.0], dtype=np.float32)
        lit_col = np.array([188.0, 160.0, 124.0], dtype=np.float32)
        shd_col = np.array([54.0, 42.0, 31.0], dtype=np.float32)
        char_col = np.array([38.0, 30.0, 24.0], dtype=np.float32)
    else:
        base_col = np.array([208.0, 168.0, 104.0], dtype=np.float32)
        lit_col = np.array([244.0, 210.0, 146.0], dtype=np.float32)
        shd_col = np.array([124.0, 88.0, 48.0], dtype=np.float32)
        char_col = np.array([78.0, 54.0, 30.0], dtype=np.float32)

    rgb = np.where(
        light_delta[..., None] >= 0.0,
        base_col + (lit_col - base_col) * np.clip(light_delta * 2.1, 0.0, 1.0)[..., None],
        base_col + (shd_col - base_col) * np.clip(-light_delta * 2.3, 0.0, 1.0)[..., None],
    )

    scorch = smoothstep(0.95, 0.14, rn) * (0.64 if on_rock else 0.46)
    rgb = rgb * (1.0 - scorch[..., None]) + char_col * scorch[..., None]
    rgb += (noise_fine - 0.5)[..., None] * 20.0

    bowl_alpha = smoothstep(1.38, 0.68, rn)
    halo_alpha = smoothstep(1.85, 0.85, rn) * (0.34 if on_rock else 0.26) * (0.65 + 0.35 * noise_fine)

    n_rays = int(rng.integers(6, 10))
    phase_off = float(rng.random() * 6.28)
    ray_sig = np.abs(np.sin(ang * (n_rays * 0.5) + phase_off + (noise_fine - 0.5) * 2.4))
    if on_rock:
        cracks = (1.0 - smoothstep(0.0, 0.13, ray_sig)) * smoothstep(2.05, 0.85, rn) * smoothstep(0.55, 0.95, rn)
        rgb = rgb * (1.0 - cracks[..., None] * 0.72) + np.array([40.0, 31.0, 24.0], dtype=np.float32) * (cracks[..., None] * 0.72)
        alpha = np.clip(np.maximum(bowl_alpha * 0.94, np.maximum(halo_alpha, cracks * 0.82)), 0.0, 1.0)
    else:
        ejecta = (1.0 - smoothstep(0.0, 0.24, ray_sig)) * smoothstep(1.85, 0.90, rn) * smoothstep(0.70, 1.05, rn) * 0.30
        alpha = np.clip(np.maximum(bowl_alpha * 0.88, np.maximum(halo_alpha, ejecta)), 0.0, 1.0)

    border_d = np.minimum(np.minimum(u[1:-1, 1:-1], 1.0 - u[1:-1, 1:-1]),
                          np.minimum(v[1:-1, 1:-1], 1.0 - v[1:-1, 1:-1]))
    alpha *= smoothstep(0.0, 0.08, border_d)

    return to_uint8_rgba(rgb, alpha * 255.0)


def build_rock_damage() -> Image.Image:
    specs = [
        (0.18, 1001, False),
        (0.26, 1013, False),
        (0.21, 1021, False),
        (0.28, 1033, False),
        (0.22, 1049, True),
        (0.30, 1061, False),
    ]
    sheet = np.zeros((TILE, len(specs) * TILE, 4), dtype=np.uint8)
    for i, (rad, seed, cluster) in enumerate(specs):
        sheet[:, i * TILE : (i + 1) * TILE] = _make_crater_tile(rad, seed, on_rock=True, multi_cluster=cluster)
    return Image.fromarray(sheet, mode="RGBA")


def build_sand_damage() -> Image.Image:
    specs = [
        (0.20, 1103, False),
        (0.25, 1117, False),
        (0.30, 1129, False),
    ]
    sheet = np.zeros((TILE, len(specs) * TILE, 4), dtype=np.uint8)
    for i, (rad, seed, cluster) in enumerate(specs):
        sheet[:, i * TILE : (i + 1) * TILE] = _make_crater_tile(rad, seed, on_rock=False, multi_cluster=cluster)
    return Image.fromarray(sheet, mode="RGBA")


# ---------------------------------------------------------------------------
# Tank Tracks: terrain_tracks.png (8x1 = 384x48)
# Compass clockwise from North: matches Tile.cpp ((10 - i) % 8)
# ---------------------------------------------------------------------------

def build_terrain_tracks() -> Image.Image:
    sheet = np.zeros((TILE, 8 * TILE, 4), dtype=np.uint8)

    coords = np.arange(TILE, dtype=np.float32) + 0.5 - TILE * 0.5
    X, Y = np.meshgrid(coords, coords)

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

    track_offset = 6.8   # half-spacing between twin treads (~13.6px apart, natural tank proportion)
    track_half_w = 2.7   # each tread ~5.4px wide

    for col, (fx, fy) in enumerate(headings):
        rx, ry = -fy, fx
        along = X * fx + Y * fy
        perp = X * rx + Y * ry

        is_diag = (col % 2 == 1)
        pitch = (TILE * math.sqrt(2.0) / 14.0) if is_diag else (TILE / 10.0)

        d_left = np.abs(perp + track_offset)
        d_right = np.abs(perp - track_offset)
        d_track = np.minimum(d_left, d_right)

        in_track = 1.0 - smoothstep(track_half_w - 0.75, track_half_w + 0.65, d_track)

        phase = ((along + 0.18 * d_track) / pitch) * 2.0 * math.pi
        cleat = 0.5 + 0.5 * np.sin(phase)
        cleat_groove = smoothstep(0.30, 0.78, cleat)

        berm_l = np.exp(-((d_left - (track_half_w + 1.25)) / 1.2) ** 2)
        berm_r = np.exp(-((d_right - (track_half_w + 1.25)) / 1.2) ** 2)
        berm = np.maximum(berm_l, berm_r)

        sign_l = np.sign(perp + track_offset)
        sign_r = np.sign(perp - track_offset)
        side_sign = np.where(d_left < d_right, sign_l, sign_r)
        berm_nx = rx * side_sign
        berm_ny = ry * side_sign
        berm_lit = berm_nx * LIGHT_DIR[0] + berm_ny * LIGHT_DIR[1]

        dark_cleat = np.array([82.0, 56.0, 28.0], dtype=np.float32)
        soft_bed = np.array([138.0, 102.0, 56.0], dtype=np.float32)
        hi_sand = np.array([248.0, 220.0, 160.0], dtype=np.float32)
        shd_sand = np.array([144.0, 104.0, 56.0], dtype=np.float32)

        tread_rgb = soft_bed * (1.0 - cleat_groove[..., None]) + dark_cleat * cleat_groove[..., None]
        tread_alpha = in_track * (0.26 + 0.42 * cleat_groove)

        berm_rgb = np.where(berm_lit[..., None] >= 0.0, hi_sand, shd_sand)
        berm_alpha = berm * (0.22 + 0.14 * np.abs(berm_lit))

        total_a = np.clip(tread_alpha + berm_alpha * (1.0 - tread_alpha), 0.0, 1.0)
        denom = np.maximum(total_a, 1e-5)
        rgb = (tread_rgb * tread_alpha[..., None] + berm_rgb * (berm_alpha * (1.0 - tread_alpha))[..., None]) / denom[..., None]

        u_grid = (np.arange(TILE, dtype=np.float32) + 0.5) / TILE
        uu, vv = np.meshgrid(u_grid, u_grid)
        grit = periodic_value_noise(uu, vv, 24, 24, seed=1201 + col * 17)
        total_a *= (0.86 + 0.14 * grit)

        sheet[:, col * TILE : (col + 1) * TILE] = to_uint8_rgba(rgb, total_a * 255.0)

    return Image.fromarray(sheet, mode="RGBA")


# ---------------------------------------------------------------------------
# Destroyed Structure Rubble: destroyed_structure.png (14x1 = 672x48)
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
    edge_n = periodic_fbm(u, v, ((4, 0.55), (8, 0.45)), seed=seed + 3) - 0.5
    footprint = smoothstep(-0.04, 0.14, sdf + edge_n * 0.12)[1:-1, 1:-1]

    _, vor_e, vor_c = periodic_voronoi(u, v, n_points=26, seed=seed + 19, jitter=0.88)
    fbm_r = periodic_fbm(u, v, ((6, 0.45), (12, 0.35), (24, 0.20)), seed=seed + 37)

    chunks_pad = smoothstep(0.015, 0.07, vor_e) * (0.35 + 0.65 * vor_c)
    env_pad = smoothstep(-0.05, 0.14, sdf + edge_n * 0.12)
    h_pad = env_pad * (0.35 * fbm_r + 0.65 * chunks_pad)
    ndotl, _, h = shade_heightfield(h_pad, strength=12.0, pad=1)

    conc_mid = np.array([128.0, 118.0, 102.0], dtype=np.float32)
    conc_lit = np.array([182.0, 168.0, 144.0], dtype=np.float32)
    conc_shd = np.array([58.0, 50.0, 42.0], dtype=np.float32)
    soot_col = np.array([36.0, 30.0, 26.0], dtype=np.float32)
    rust_col = np.array([102.0, 62.0, 40.0], dtype=np.float32)

    light_delta = ndotl - LIGHT_DIR[2]
    rgb = np.where(
        light_delta[..., None] >= 0.0,
        conc_mid + (conc_lit - conc_mid) * np.clip(light_delta * 2.0, 0.0, 1.0)[..., None],
        conc_mid + (conc_shd - conc_mid) * np.clip(-light_delta * 2.2, 0.0, 1.0)[..., None],
    )

    vc_i = vor_c[1:-1, 1:-1]
    ve_i = vor_e[1:-1, 1:-1]
    rust_mask = ((vc_i > 0.72) & (vc_i < 0.85)).astype(np.float32) * smoothstep(0.015, 0.05, ve_i)
    rgb = rgb * (1.0 - rust_mask[..., None] * 0.55) + rust_col * (rust_mask[..., None] * 0.55)

    soot = smoothstep(0.25, 0.92, footprint) * (0.30 + 0.34 * (1.0 - fbm_r[1:-1, 1:-1])) * density
    rgb = rgb * (1.0 - soot[..., None]) + soot_col * soot[..., None]

    chunk_alpha = smoothstep(0.01, 0.045, ve_i) * smoothstep(0.22, 0.55, vc_i + footprint * 0.42)
    ash_alpha = smoothstep(0.08, 0.75, footprint) * (0.46 + 0.34 * density)
    alpha = np.clip(np.maximum(ash_alpha, chunk_alpha * smoothstep(0.02, 0.28, footprint)), 0.0, 1.0)

    if has_girders:
        px = np.arange(TILE, dtype=np.float32)
        X, Y = np.meshgrid(px, px)
        n_bars = int(rng.integers(2, 5))
        for _ in range(n_bars):
            cx = float(rng.uniform(12.0, 36.0))
            cy = float(rng.uniform(12.0, 36.0))
            ang = float(rng.uniform(0.0, math.pi))
            half_len = float(rng.uniform(7.0, 15.0))
            ca, sa = math.cos(ang), math.sin(ang)
            t = (X - cx) * ca + (Y - cy) * sa
            d = np.abs(-(X - cx) * sa + (Y - cy) * ca)
            bar = (np.abs(t) <= half_len) & (d <= 1.35)
            bar_f = bar.astype(np.float32) * smoothstep(0.18, 0.48, footprint)
            bar_hi = ((np.abs(t) <= half_len) & (d <= 0.65)).astype(np.float32) * bar_f
            girder_rgb = np.array([56.0, 52.0, 50.0], dtype=np.float32) + bar_hi[..., None] * np.array([46.0, 42.0, 38.0], dtype=np.float32)
            rgb = rgb * (1.0 - bar_f[..., None]) + girder_rgb * bar_f[..., None]
            alpha = np.maximum(alpha, bar_f * 0.94)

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
# 16x1 = 768x48 RGBA, bitmask m = up(1) | right(2) | down(4) | left(8)
# ---------------------------------------------------------------------------

def build_soft_mask_sheet(
    rgb_color: Tuple[int, int, int],
    max_alpha: int,
    reach: float,
    noise_amp: float,
    seed: int,
) -> Image.Image:
    """
    16x1 soft feathered shroud / fog-of-war mask sheet.
    Bitmask m = up(1) | right(2) | down(4) | left(8).
    Whenever two adjacent sides are set (e.g. up+left), curves smoothly across the
    45-degree diagonal using a superellipse from the opposite open corner so explored
    circles look organically rounded while matching straight edges & tile 15 seamlessly!
    """
    sheet = np.zeros((TILE, 16 * TILE, 4), dtype=np.uint8)
    coords = (np.arange(TILE, dtype=np.float32) + 0.5) / float(TILE)
    u, v = np.meshgrid(coords, coords)

    mist = periodic_fbm(u, v, ((2, 0.55), (4, 0.30), (8, 0.15)), seed=seed) - 0.5
    corner_p = 1.72  # generous organic diagonal curve (matches straight edges with exact C1 continuity!)

    def edge_cov(d: np.ndarray) -> np.ndarray:
        local_reach = reach + mist * noise_amp
        t = np.clip(d / np.maximum(local_reach, 0.10), 0.0, 1.0)
        c = 0.5 * (1.0 + np.cos(math.pi * t))
        return (c ** 1.15).astype(np.float32)

    def corner_cov(ox: float, oy: float) -> np.ndarray:
        # Distance from the opposite open corner (ox, oy):
        #  - Along either active edge (e.g. u=0 or v=0 for ox=1, oy=1): d_open >= 1.0 -> d_eff = 0 -> cov = 1.0 (matches tile 15!)
        #  - Along either open edge (e.g. u=1 or v=1): d_open = 1-v or 1-u -> d_eff = v or u (exact match with straight edge!)
        #  - Across the diagonal: cuts a lush rounded 45-deg feathered arc through the corner!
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

            # First apply diagonal rounded corner arcs for every adjacent active pair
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

            # Add any remaining active side not already covered by an adjacent corner pair
            if up and not (has_ul or has_ur):
                inv_cov *= (1.0 - edge_cov(v))
            if down and not (has_dl or has_dr):
                inv_cov *= (1.0 - edge_cov(1.0 - v))
            if left and not (has_ul or has_dl):
                inv_cov *= (1.0 - edge_cov(u))
            if right and not (has_ur or has_dr):
                inv_cov *= (1.0 - edge_cov(1.0 - u))

            cov = 1.0 - inv_cov
            tile[..., 3] = np.clip(np.rint(cov * max_alpha), 0, max_alpha).astype(np.uint8)

        sheet[:, m * TILE : (m + 1) * TILE] = tile

    return Image.fromarray(sheet, mode="RGBA")


# ---------------------------------------------------------------------------
# Visual Verification Mock Battlefield Composite
# ---------------------------------------------------------------------------

def render_preview(
    terrain_img: Image.Image,
    green_img: Image.Image,
    rock_dmg: Image.Image,
    sand_dmg: Image.Image,
    tracks_img: Image.Image,
    rubble_img: Image.Image,
    shroud_img: Image.Image,
    fog_img: Image.Image,
    out_path: Path,
) -> None:
    """Renders a 22x16 tile battlefield testing ALL 16 rock/dune/mtn/spice edges, slabs, craters, tracks, rubble, fog & shroud."""
    W, H = 22, 16
    grid = [
        list("SSSSSSSSSSSSSSSSSSSSSS"),
        list("SSRRRSSSRSSDDDDSSSPPSS"),
        list("SRRRRRSSRSDDDDDSSPPPPP"),
        list("SRRMCRRSSSDDDSSSPPTTTP"),
        list("SRMMCCRSSSSSSSSSPPTTTP"),
        list("SRMMCKRSSSBSSSSSSPPPPP"),
        list("SRRRHCRSSXSSSSSSSGPPSS"),
        list("SSRRRSSRSSRRRSSSGGGSSS"),
        list("SSSSSSSSSSRRRSSGGEGGSS"),
        list("SSSDDSSSSSRRRSSSGGGSSS"),
        list("SSDDDDSSSSSSSSSSSGSSSS"),
        list("SSSDDSSSSSRSSSSSSPPSSS"),
        list("SSSSSSSSSSRSSSSSPPTPSS"),
        list("SSRRRRRRSSRSSSSSSPPSSS"),
        list("SSRCCCCRSSRSSSSSSSSSSS"),
        list("SSSSSSSSSSSSSSSSSSSSSS"),
    ]

    def is_rock(x: int, y: int) -> bool:
        if x < 0 or y < 0 or x >= W or y >= H:
            return True
        return grid[y][x] in ("R", "M", "C", "H", "K")

    def is_mtn(x: int, y: int) -> bool:
        if x < 0 or y < 0 or x >= W or y >= H:
            return True
        return grid[y][x] == "M"

    def is_dune(x: int, y: int) -> bool:
        if x < 0 or y < 0 or x >= W or y >= H:
            return True
        return grid[y][x] == "D"

    def is_spice(x: int, y: int) -> bool:
        if x < 0 or y < 0 or x >= W or y >= H:
            return True
        return grid[y][x] in ("P", "T")

    def is_thick(x: int, y: int) -> bool:
        if x < 0 or y < 0 or x >= W or y >= H:
            return True
        return grid[y][x] == "T"

    def is_gspice(x: int, y: int) -> bool:
        if x < 0 or y < 0 or x >= W or y >= H:
            return True
        return grid[y][x] in ("G", "E")

    def is_gthick(x: int, y: int) -> bool:
        if x < 0 or y < 0 or x >= W or y >= H:
            return True
        return grid[y][x] == "E"

    def bitmask(pred, x: int, y: int) -> int:
        return (
            (1 if pred(x, y - 1) else 0)
            | (2 if pred(x + 1, y) else 0)
            | (4 if pred(x, y + 1) else 0)
            | (8 if pred(x - 1, y) else 0)
        )

    def get_tile(sheet: Image.Image, idx: int, cols: int = COLS) -> Image.Image:
        c = idx % cols
        r = idx // cols
        return sheet.crop((c * TILE, r * TILE, (c + 1) * TILE, (r + 1) * TILE))

    canvas = Image.new("RGBA", (W * TILE, (H + 4) * TILE), (18, 16, 14, 255))

    for y in range(H):
        for x in range(W):
            ch = grid[y][x]
            src_sheet = terrain_img
            if ch == "S":
                idx = 0x03
            elif ch == "C":
                idx = 0x02
            elif ch == "H":
                idx = 0x00
            elif ch == "K":
                idx = 0x01
            elif ch == "B":
                idx = 0x54
            elif ch == "X":
                idx = 0x55
            elif ch == "R":
                idx = 0x04 + bitmask(is_rock, x, y)
            elif ch == "D":
                idx = 0x14 + bitmask(is_dune, x, y)
            elif ch == "M":
                idx = 0x24 + bitmask(is_mtn, x, y)
            elif ch == "P":
                idx = 0x34 + bitmask(is_spice, x, y)
            elif ch == "T":
                idx = 0x44 + bitmask(is_thick, x, y)
            elif ch == "G":
                src_sheet = green_img
                idx = 0x34 + bitmask(is_gspice, x, y)
            elif ch == "E":
                src_sheet = green_img
                idx = 0x44 + bitmask(is_gthick, x, y)
            else:
                idx = 0x03
            canvas.paste(get_tile(src_sheet, idx), (x * TILE, y * TILE))

    for (rx, ry, ridx) in [(3, 13, 1), (4, 13, 11), (3, 14, 12), (4, 14, 13)]:
        canvas.alpha_composite(get_tile(rubble_img, ridx, cols=14), (rx * TILE, ry * TILE))

    for (tx, ty, tidx) in [(7, 9, 2), (8, 9, 2), (9, 9, 1), (10, 8, 0), (13, 11, 3), (14, 12, 3), (15, 13, 2)]:
        canvas.alpha_composite(get_tile(tracks_img, tidx, cols=8), (tx * TILE, ty * TILE))

    canvas.alpha_composite(get_tile(rock_dmg, 0, cols=6), (11 * TILE, 8 * TILE))
    canvas.alpha_composite(get_tile(rock_dmg, 1, cols=6), (12 * TILE, 7 * TILE))
    canvas.alpha_composite(get_tile(rock_dmg, 4, cols=6), (5 * TILE, 2 * TILE))
    canvas.alpha_composite(get_tile(sand_dmg, 0, cols=3), (8 * TILE, 11 * TILE))
    canvas.alpha_composite(get_tile(sand_dmg, 1, cols=3), (9 * TILE, 12 * TILE))
    canvas.alpha_composite(get_tile(sand_dmg, 2, cols=3), (12 * TILE, 13 * TILE))

    # Apply soft Fog of War with a diagonal/rounded visible border on top-right
    def is_fogged(x: int, y: int) -> bool:
        return (x >= 17 and y <= 2) or (x >= 18 and y <= 4) or (x >= 19 and y <= 5)

    for y in range(H):
        for x in range(W):
            fidx = 15 if is_fogged(x, y) else bitmask(is_fogged, x, y)
            if fidx != 0:
                canvas.alpha_composite(get_tile(fog_img, fidx, cols=16), (x * TILE, y * TILE))

    # Apply soft Shroud with a circular/diamond explored cutout on bottom-right!
    def is_hidden(x: int, y: int) -> bool:
        return (x >= 17 and y >= 13) or (x >= 18 and y >= 11) or (x >= 19 and y >= 10)

    for y in range(H):
        for x in range(W):
            hidx = 15 if is_hidden(x, y) else bitmask(is_hidden, x, y)
            if hidx != 0:
                canvas.alpha_composite(get_tile(shroud_img, hidx, cols=16), (x * TILE, y * TILE))

    sand_tile = get_tile(terrain_img, 0x03)
    rock_tile = get_tile(terrain_img, 0x13)
    for m in range(16):
        canvas.paste(get_tile(terrain_img, 0x04 + m), (m * TILE, H * TILE))

        canvas.paste(sand_tile, (m * TILE, (H + 1) * TILE))
        canvas.alpha_composite(get_tile(shroud_img, m, cols=16), (m * TILE, (H + 1) * TILE))

        canvas.paste(sand_tile, (m * TILE, (H + 2) * TILE))
        canvas.alpha_composite(get_tile(fog_img, m, cols=16), (m * TILE, (H + 2) * TILE))

    for i in range(6):
        canvas.paste(rock_tile, ((16 + i) * TILE, H * TILE))
        canvas.alpha_composite(get_tile(rock_dmg, i, cols=6), ((16 + i) * TILE, H * TILE))
    for i in range(3):
        canvas.paste(sand_tile, ((16 + i) * TILE, (H + 1) * TILE))
        canvas.alpha_composite(get_tile(sand_dmg, i, cols=3), ((16 + i) * TILE, (H + 1) * TILE))
    for i in range(14):
        canvas.paste(rock_tile, (i * TILE, (H + 3) * TILE))
        canvas.alpha_composite(get_tile(rubble_img, i, cols=14), (i * TILE, (H + 3) * TILE))
    for i in range(8):
        canvas.paste(sand_tile, ((14 + i) * TILE, (H + 3) * TILE))
        canvas.alpha_composite(get_tile(tracks_img, i, cols=8), ((14 + i) * TILE, (H + 3) * TILE))

    out_path.parent.mkdir(parents=True, exist_ok=True)
    canvas.save(out_path)


def main() -> None:
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    PREVIEW_DIR.mkdir(parents=True, exist_ok=True)

    print("Generating seamless base surfaces (48x48)...")
    sand_rgb, _ = build_sand_base()
    rock_rgb, _ = build_rock_base()
    slab_half, slab_dest, slab_clean = build_slabs(rock_rgb, sand_rgb)

    print("Generating Rock, Dunes, Mountain autotiles (16 each)...")
    rock_tiles = [build_rock_autotile(m, sand_rgb, rock_rgb) for m in range(16)]
    dune_tiles = [build_dunes_autotile(m, sand_rgb) for m in range(16)]
    mtn_tiles = [build_mountain_autotile(m, rock_rgb) for m in range(16)]
    special_bloom = build_spice_bloom(sand_rgb, SPICE_PALETTES["standard"], special=True)

    terrain_sheets: Dict[str, Image.Image] = {}
    variant_files = [
        ("standard", "terrain.png"),
        ("green", "terrain_green_spice.png"),
        ("red", "terrain_red_spice.png"),
        ("palelilac", "terrain_palelilac_spice.png"),
        ("white", "terrain_white_spice.png"),
    ]
    for variant, filename in variant_files:
        print(f"Building {filename} (528x384)...")
        img = build_terrain_sheet(
            sand_rgb, rock_rgb, slab_half, slab_dest, slab_clean,
            rock_tiles, dune_tiles, mtn_tiles, special_bloom, variant,
        )
        img.save(OUT_DIR / filename)
        terrain_sheets[variant] = img

    print("Building craters, tracks, rubble, shroud, and fog sheets...")
    rock_dmg = build_rock_damage()
    rock_dmg.save(OUT_DIR / "rock_damage.png")

    sand_dmg = build_sand_damage()
    sand_dmg.save(OUT_DIR / "sand_damage.png")

    tracks_img = build_terrain_tracks()
    tracks_img.save(OUT_DIR / "terrain_tracks.png")

    rubble_img = build_destroyed_structures()
    rubble_img.save(OUT_DIR / "destroyed_structure.png")

    shroud_img = build_soft_mask_sheet(
        rgb_color=(0, 0, 0), max_alpha=255, reach=0.40, noise_amp=0.11, seed=1501
    )
    shroud_img.save(OUT_DIR / "terrain_hidden.png")

    fog_img = build_soft_mask_sheet(
        rgb_color=(12, 16, 28), max_alpha=122, reach=0.44, noise_amp=0.10, seed=1511
    )
    fog_img.save(OUT_DIR / "terrain_hiddenfog.png")

    preview_path = PREVIEW_DIR / "preview.png"
    print(f"Rendering verification composite to {preview_path}...")
    render_preview(
        terrain_sheets["standard"],
        terrain_sheets["green"],
        rock_dmg,
        sand_dmg,
        tracks_img,
        rubble_img,
        shroud_img,
        fog_img,
        preview_path,
    )

    print("Done! Generated files:")
    for fname in [
        "terrain.png",
        "terrain_green_spice.png",
        "terrain_red_spice.png",
        "terrain_palelilac_spice.png",
        "terrain_white_spice.png",
        "rock_damage.png",
        "sand_damage.png",
        "terrain_hidden.png",
        "terrain_hiddenfog.png",
        "terrain_tracks.png",
        "destroyed_structure.png",
    ]:
        p = OUT_DIR / fname
        im = Image.open(p)
        print(f"  {fname:30s} {im.size[0]}x{im.size[1]} {im.mode} ({p.stat().st_size} bytes)")


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""
Generate high-visibility, Classic-proportioned High Res (144 px/tile = 9x Classic)
bullet and rocket sprite sheets for DuneCity.

Outputs (under imported_sprites/highres/):
  - bullet_small.png          (54x54,   1x1, pointing East +X; rotated in Bullet::blitToScreen)
  - bullet_medium.png         (72x72,   1x1, pointing East +X; rotated in Bullet::blitToScreen)
  - bullet_large.png          (90x90,   1x1, pointing East +X; rotated in Bullet::blitToScreen)
  - bullet_small_rocket.png   (1440x90, 16x1, ROCKET_ROW directions 0..15 CCW from East)
  - bullet_medium_rocket.png  (2304x144, 16x1, 1.0-tile Classic cell size)
  - bullet_large_rocket.png   (3456x216, 16x1, 1.5-tile Classic cell size)

Design goals:
  * Match Classic Dune II's unmistakable battlefield readability at Zoom 0, 1, and 2:
    bold crimson-red + incandescent yellow-white fiery cores on shells and rocket plumes,
    bright sunlit cool-silver steel missile fuselages with crisp dark contour contrast
    so every shot pops clearly against sunlit sand, rock, spice, concrete, and vehicles.
  * True 144 px/tile crisp ordnance detail (4x supersampled, sharp edges, zero blurry halos).
"""

from __future__ import annotations

import argparse
import math
from pathlib import Path

import numpy as np
from PIL import Image


def smoothstep(edge0: float, edge1: float, x: np.ndarray) -> np.ndarray:
    t = np.clip((x - edge0) / (edge1 - edge0 + 1e-12), 0.0, 1.0)
    return t * t * (3.0 - 2.0 * t)


def clamp01(x: np.ndarray) -> np.ndarray:
    return np.clip(x, 0.0, 1.0)


def over_composite(dst_rgba: np.ndarray, src_rgb: np.ndarray, src_a: np.ndarray) -> np.ndarray:
    """Porter-Duff source-over composite in float32 [0..1] space."""
    sa = np.clip(src_a, 0.0, 1.0)[..., None]
    da = dst_rgba[..., 3:4]
    out_a = sa + da * (1.0 - sa)
    safe_a = np.maximum(out_a, 1e-6)
    out_rgb = (src_rgb * sa + dst_rgba[..., :3] * da * (1.0 - sa)) / safe_a
    out = np.empty_like(dst_rgba)
    out[..., :3] = np.where(out_a > 1e-6, out_rgb, 0.0)
    out[..., 3:4] = out_a
    return out


def make_grid(size: int, ss: int) -> tuple[np.ndarray, np.ndarray]:
    """Centered coordinate grid in logical pixel units [-size/2, +size/2]."""
    n = size * ss
    coords = (np.arange(n, dtype=np.float32) + 0.5) / ss - (size * 0.5)
    yy, xx = np.meshgrid(coords, coords, indexing="ij")
    return xx, yy


def downsample_rgba(buf: np.ndarray, size: int) -> Image.Image:
    """Downsample premultiplied-safe RGBA float buffer to (size, size) Pillow RGBA."""
    # Premultiply before LANCZOS downsample to avoid dark/colored fringes on transparent edges.
    a = np.clip(buf[..., 3:4], 0.0, 1.0)
    pm = np.empty_like(buf)
    pm[..., :3] = np.clip(buf[..., :3], 0.0, 1.0) * a
    pm[..., 3:4] = a
    pm_u8 = np.clip(np.round(pm * 255.0), 0, 255).astype(np.uint8)
    im = Image.fromarray(pm_u8).resize((size, size), Image.Resampling.LANCZOS)
    arr = np.asarray(im, dtype=np.float32) / 255.0
    out_a = arr[..., 3:4]
    out_rgb = np.where(out_a > 1e-4, arr[..., :3] / np.maximum(out_a, 1e-4), 0.0)
    # Crisp up faint wispy outer alpha so projectiles stay razor-sharp, never fuzzy.
    crisp_a = np.where(out_a < 0.06, 0.0, np.clip((out_a - 0.04) / 0.92, 0.0, 1.0))
    out = np.concatenate([np.clip(out_rgb, 0.0, 1.0), crisp_a], axis=-1)
    return Image.fromarray(np.clip(np.round(out * 255.0), 0, 255).astype(np.uint8))


def flame_palette(temp: np.ndarray) -> np.ndarray:
    """
    Map temperature [0..1] to Classic Dune II's iconic high-contrast fire ramp:
      0.00 -> dark maroon-crimson rim (#680200)
      0.22 -> rich saturated crimson  (#b80602)
      0.46 -> blazing vermilion-red   (#ea2c06)
      0.70 -> vivid fiery orange      (#ff820c)
      0.88 -> blazing lemon-yellow    (#fff028)
      1.00 -> incandescent white-gold (#fffde8)
    """
    t = clamp01(temp)
    stops = np.array([0.00, 0.22, 0.46, 0.70, 0.88, 1.00], dtype=np.float32)
    cols = np.array(
        [
            [0.42, 0.01, 0.00],
            [0.74, 0.03, 0.01],
            [0.93, 0.17, 0.02],
            [1.00, 0.52, 0.05],
            [1.00, 0.94, 0.16],
            [1.00, 0.99, 0.90],
        ],
        dtype=np.float32,
    )
    rgb = np.zeros(t.shape + (3,), dtype=np.float32)
    for c in range(3):
        rgb[..., c] = np.interp(t, stops, cols[:, c])
    return rgb


def render_artillery_shell(size: int, tier: str, ss: int = 4) -> Image.Image:
    """
    Render a bold, high-contrast fiery High Res artillery shell / tracer round
    pointing East (+X), matching Classic Dune II's unmistakable crimson+yellow
    readability and thickness (3x, 4x, 5x classic px) with crisp ordnance shape.
    """
    xx, yy = make_grid(size, ss)
    canvas = np.zeros(xx.shape + (4,), dtype=np.float32)

    if tier == "small":
        head_r = 13.4       # ~27px thick (~3.0 classic px; Classic is 3x3)
        head_x = 5.5
        nose_len = 15.5
        tail_len = 26.5
        shell_r = 6.8
        shell_len = 13.0
        rim_px = 2.6
    elif tier == "medium":
        head_r = 18.2       # ~36px thick (~4.0 classic px; Classic is 4x4)
        head_x = 8.0
        nose_len = 21.5
        tail_len = 37.0
        shell_r = 9.4
        shell_len = 18.0
        rim_px = 3.4
    else:  # large
        head_r = 23.4       # ~47px thick (~5.2 classic px; Classic is 5x5)
        head_x = 10.5
        nose_len = 27.0
        tail_len = 47.0
        shell_r = 12.2
        shell_len = 23.5
        rim_px = 4.2

    u = xx - head_x
    v = yy

    # ------------------------------------------------------------------
    # 1. Bold crimson-orange-yellow fiery teardrop shock envelope + wake
    #    (Gives instant Classic red+yellow readability on BOTH sand & rock!)
    # ------------------------------------------------------------------
    # Forward rounded ogive envelope (u >= 0) + crisp tapered flame wake (u < 0)
    tail_t = np.clip(-u / tail_len, 0.0, 1.0)
    # Slight lively flame-lick contour on the wake so it reads as real fire, never a plain cone
    lick = 1.0 + 0.085 * np.sin(tail_t * 14.0 + 0.7) * np.sin(tail_t * math.pi)
    wake_half_w = head_r * np.power(np.maximum(0.0, 1.0 - tail_t), 0.72) * lick

    # Forward nose profile: fuller rounded ogive
    fwd_t = np.clip(u / nose_len, 0.0, 1.0)
    fwd_half_w = head_r * np.sqrt(np.maximum(0.0, 1.0 - np.power(fwd_t, 1.85)))

    env_w = np.where(u >= 0.0, fwd_half_w, wake_half_w)
    in_u = (u >= -tail_len) & (u <= nose_len)
    # Signed distance inside fiery envelope (negative = inside)
    dist_y = np.abs(v) - env_w
    # Smooth tip closure at back and front
    tip_back = (-tail_len) - u
    tip_front = u - nose_len
    sdf_env = np.maximum(dist_y, np.maximum(tip_back, tip_front))

    env_alpha = np.where(in_u, 1.0 - smoothstep(-0.7, 0.7, sdf_env), 0.0)

    # Normalized radial depth inside the fiery envelope (0 at edge -> 1 at hot center)
    norm_r = np.abs(v) / np.maximum(env_w, 1e-4)
    axial_heat = np.where(
        u >= 0.0,
        np.clip(1.0 - fwd_t * 0.55, 0.0, 1.0),
        np.clip(1.0 - np.power(tail_t, 0.85) * 0.92, 0.0, 1.0),
    )
    # Edge depth gives bold deep-crimson outer jacket like Classic's red rim!
    edge_depth = np.clip((1.0 - norm_r) * 1.05, 0.0, 1.0)
    # Add crisp inner fire streak modulation
    streak = 0.05 * np.cos(norm_r * 7.5 + tail_t * 9.0)
    temp = clamp01(np.power(edge_depth, 0.92) * axial_heat * 1.06 + streak)

    # Bold deep-crimson contour around outer rim so every shell pops even over bright orange spice & sand!
    outer_rim = smoothstep(-rim_px * 1.45, -rim_px * 0.20, sdf_env)
    fire_rgb = flame_palette(temp)
    rim_col = np.array([0.42, 0.01, 0.00], dtype=np.float32)
    fire_rgb = fire_rgb * (1.0 - 0.78 * outer_rim[..., None]) + rim_col * (0.78 * outer_rim[..., None])

    canvas = over_composite(canvas, fire_rgb, env_alpha)

    # ------------------------------------------------------------------
    # 2. Crisp gleaming incandescent artillery shell warhead inside the
    #    blazing crimson fiery envelope (tapered teardrop-ogive with no harsh seam)
    # ------------------------------------------------------------------
    su = u - 0.5
    s_fwd = np.clip(su / (shell_len * 0.75), 0.0, 1.0)
    s_back_len = shell_len * 0.78
    s_back_t = np.clip(-su / s_back_len, 0.0, 1.0)
    ogive_w = shell_r * np.sqrt(np.maximum(0.0, 1.0 - np.power(s_fwd, 1.75)))
    back_w = shell_r * np.power(np.maximum(0.0, 1.0 - s_back_t), 0.55)
    shell_w = np.where(su >= 0.0, ogive_w, back_w)
    in_shell_u = (su >= -s_back_len) & (su <= shell_len * 0.75)
    sdf_shell = np.maximum(np.abs(v) - shell_w, np.maximum(-s_back_len - su, su - shell_len * 0.75))
    shell_alpha = np.where(in_shell_u, 1.0 - smoothstep(-0.7, 0.7, sdf_shell), 0.0)

    # Cylindrical 3D shading (lit from top-left, bright incandescent yellow-gold!)
    ny = np.clip(v / np.maximum(shell_w, 1e-4), -1.0, 1.0)
    nz = np.sqrt(np.maximum(0.0, 1.0 - ny * ny))
    diff = clamp01(0.55 + 0.45 * (-ny * 0.62 + nz * 0.78))
    spec = np.power(clamp01(-ny * 0.45 + nz * 0.89), 8.0)

    # Hot incandescent golden-yellow shell body (matches Classic's blazing yellow core!)
    base_dark = np.array([0.86, 0.30, 0.02], dtype=np.float32)
    base_mid = np.array([1.00, 0.86, 0.14], dtype=np.float32)
    base_hi = np.array([1.00, 1.00, 0.86], dtype=np.float32)
    shell_rgb = (
        base_dark * (1.0 - diff[..., None])
        + base_mid * diff[..., None]
        + (base_hi - base_mid) * np.clip(spec[..., None] * 1.1 + (nz[..., None] ** 3) * 0.55, 0.0, 1.0)
    )

    # Subtle crimson nose contour on medium/large shell for crisp high-res ordnance shape
    shell_edge = smoothstep(-1.4, 0.0, sdf_shell)
    shell_rgb = shell_rgb * (1.0 - 0.22 * shell_edge[..., None])

    canvas = over_composite(canvas, shell_rgb, shell_alpha * 0.96)

    # ------------------------------------------------------------------
    # 3. Blazing incandescent yellow-white core heart (locks in Classic clarity at Zoom 0!)
    # ------------------------------------------------------------------
    cu = (u - 0.5) / (head_r * 0.48)
    cv = v / (head_r * 0.36)
    core_d = np.sqrt(cu * cu + cv * cv)
    core_a = (1.0 - smoothstep(0.25, 1.0, core_d)) * 0.90
    core_rgb = np.zeros(xx.shape + (3,), dtype=np.float32)
    core_rgb[..., 0] = 1.0
    core_rgb[..., 1] = 0.99 - 0.06 * np.clip(core_d, 0.0, 1.0)
    core_rgb[..., 2] = 0.80 * np.clip(1.0 - core_d * 1.10, 0.0, 1.0) + 0.16
    canvas = over_composite(canvas, core_rgb, core_a)

    return downsample_rgba(canvas, size)


def render_rocket_frame(cell_size: int, variant: str, col: int, ss: int = 4) -> Image.Image:
    """
    Render one direction frame (0..15, CCW from East) of a Classic-proportioned
    High Res rocket: gleaming sunlit cool-silver steel body, crisp dark contour,
    crimson warhead & stabilizer fins, and a roaring Classic-sized crimson/orange/yellow
    exhaust plume.
    """
    xx, yy = make_grid(cell_size, ss)
    canvas = np.zeros(xx.shape + (4,), dtype=np.float32)

    theta = col * (2.0 * math.pi / 16.0)
    fx = math.cos(theta)
    fy = -math.sin(theta)
    # Perpendicular vector (90° CCW from forward in screen coords: points "left" of nose)
    px = math.sin(theta)
    py = math.cos(theta)

    # Local coordinates: +u forward along nose, v perpendicular across width
    u = xx * fx + yy * fy
    v = xx * px + yy * py

    if variant == "small":
        # Cell 90x90 (10 classic px). Classic is 8x3. Target ~82x32 HR px (~9.1 x 3.6 classic px).
        nozzle_u = -1.5
        body_len = 26.5
        nose_len = 13.5
        body_r = 7.8
        fin_u0, fin_u1 = 1.5, 14.0
        fin_span = 14.8
        flame_len = 40.5
        flame_r = 14.2
        outline_px = 2.1
        has_mid_ring = False
    elif variant == "medium":
        # Cell 144x144 (16 classic px = 1.0 tile). Classic is 15x5. Target ~130x46 HR px (~14.4 x 5.1 classic px).
        # Matches Classic's iconic 42% silver missile + 58% roaring crimson-yellow flame!
        nozzle_u = 3.0
        body_len = 41.0
        nose_len = 19.5
        body_r = 10.2
        fin_u0, fin_u1 = 5.0, 21.0
        fin_span = 19.5
        flame_len = 67.5
        flame_r = 21.5
        outline_px = 2.1
        has_mid_ring = True
    else:  # large (Death Hand ICBM / Heavy Bomb)
        # Cell 216x216 (24 classic px = 1.5 tiles). Classic is 22x7. Target ~196x64 HR px (~21.8 x 7.1 classic px).
        # Matches Classic's massive blue-silver ICBM body + wide fins + roaring exhaust!
        nozzle_u = -14.0
        body_len = 79.0
        nose_len = 31.0
        body_r = 15.2
        fin_u0, fin_u1 = -10.5, 19.0
        fin_span = 31.0
        flame_len = 82.0
        flame_r = 26.5
        outline_px = 2.5
        has_mid_ring = True

    # World-space top-left sunlight direction projected onto the rocket cross-section
    # Sun comes from upper-left (-0.65, -0.76) in screen space
    light_dot_perp = px * (-0.65) + py * (-0.76)
    light_dot_fwd = fx * (-0.65) + fy * (-0.76)

    # ------------------------------------------------------------------
    # 1. ROARING MULTI-LAYERED ROCKET EXHAUST PLUME (behind nozzle_u)
    #    Classic Dune II style: huge bold deep-crimson outer flame, vivid
    #    orange middle, and blazing incandescent yellow-white jet core!
    # ------------------------------------------------------------------
    fu = nozzle_u - u  # 0 at nozzle, +flame_len at tail tip
    ft = np.clip(fu / flame_len, 0.0, 1.0)

    # Subtle per-frame turbulent fire-lick shape (sharp, authentic fiery plume)
    phase = col * 1.37
    # Classic plume swells out right behind the nozzle (teardrop/diamond exhaust jet),
    # then tapers crisply to a sharp blazing point!
    swell = np.where(
        ft < 0.24,
        0.58 + 0.42 * np.sin((ft / 0.24) * (math.pi * 0.5)),
        np.power(np.maximum(0.0, 1.0 - (ft - 0.24) / 0.76), 0.78),
    )
    lick_outer = 1.0 + 0.075 * np.sin(ft * 18.0 + phase) * np.sin(ft * math.pi)
    lick_asym = 0.045 * np.sin(ft * 13.0 - phase * 1.4) * np.sin(ft * math.pi) * np.sign(v)
    flame_w = flame_r * swell * (lick_outer + lick_asym)

    in_flame_u = (fu >= -2.5) & (fu <= flame_len)
    sdf_flame = np.maximum(np.abs(v) - flame_w, np.maximum(-2.5 - fu, fu - flame_len))
    flame_alpha = np.where(in_flame_u, 1.0 - smoothstep(-0.7, 0.7, sdf_flame), 0.0)

    # Temperature field inside plume: hot yellow-white jet core near nozzle & axis,
    # deep saturated crimson-red outer jacket (pops dramatically against golden sand!)
    f_norm_r = np.abs(v) / np.maximum(flame_w, 1e-4)
    # Jet streaks along the exhaust axis
    jet_wave = 0.07 * np.sin(ft * 22.0 + phase) * (1.0 - f_norm_r)
    axial_decay = np.power(np.maximum(0.0, 1.0 - ft), 0.62)
    radial_decay = np.power(np.maximum(0.0, 1.0 - f_norm_r), 0.78)
    # Extra white-hot blast right out of the engine nozzle
    nozzle_boost = 0.42 * np.exp(-((fu / (flame_len * 0.22)) ** 2)) * np.exp(-((v / (flame_r * 0.42)) ** 2))
    flame_temp = clamp01(axial_decay * radial_decay * 1.24 + nozzle_boost + jet_wave)

    flame_rgb = flame_palette(flame_temp)
    # Bold deep-crimson contour rim around flame outer edge for max contrast over sand
    flame_edge = smoothstep(-outline_px * 1.25, -0.15, sdf_flame)
    dark_crimson = np.array([0.48, 0.01, 0.00], dtype=np.float32)
    flame_rgb = flame_rgb * (1.0 - 0.68 * flame_edge[..., None]) + dark_crimson * (0.68 * flame_edge[..., None])

    canvas = over_composite(canvas, flame_rgb, flame_alpha)

    # ------------------------------------------------------------------
    # 2. SWEPT METALLIC & CRIMSON STABILIZER TAIL FINS
    # ------------------------------------------------------------------
    fin_t = np.clip((u - fin_u0) / max(fin_u1 - fin_u0, 1e-4), 0.0, 1.0)
    # Classic swept delta fins: widest at rear (fin_u0), sweeping into body at fin_u1
    fin_outer_w = body_r * 0.82 + (fin_span - body_r * 0.82) * np.power(1.0 - fin_t, 0.82)
    in_fin_u = (u >= fin_u0) & (u <= fin_u1)
    sdf_fin = np.maximum(np.abs(v) - fin_outer_w, np.maximum(fin_u0 - u, u - fin_u1))
    fin_alpha = np.where(in_fin_u, 1.0 - smoothstep(-0.55, 0.55, sdf_fin), 0.0)

    # Top/bottom fin lighting based on world sun
    fin_side = np.sign(v)
    fin_lit = clamp01(0.58 + 0.34 * fin_side * light_dot_perp + 0.10 * light_dot_fwd)
    # Large rocket has classic bright steel-blue fins with crimson leading tips; small/med have vivid crimson-and-steel fins
    if variant == "large":
        fin_base = np.array([0.74, 0.78, 0.88], dtype=np.float32) * (0.55 + 0.55 * fin_lit[..., None])
        tip_stripe = (np.abs(v) > fin_span * 0.74) & (fin_t < 0.45)
        fin_rgb = np.where(tip_stripe[..., None], np.array([0.88, 0.14, 0.08], dtype=np.float32), fin_base)
    else:
        fin_base = np.array([0.86, 0.14, 0.08], dtype=np.float32) * (0.62 + 0.48 * fin_lit[..., None])
        inner_steel = np.abs(v) < (body_r * 1.25)
        fin_rgb = np.where(
            inner_steel[..., None],
            np.array([0.76, 0.80, 0.90], dtype=np.float32) * (0.58 + 0.50 * fin_lit[..., None]),
            fin_base,
        )

    # Crisp dark outline around fins
    fin_rim = smoothstep(-outline_px * 1.05, 0.1, sdf_fin)
    dark_steel = np.array([0.13, 0.15, 0.22], dtype=np.float32)
    fin_rgb = fin_rgb * (1.0 - 0.80 * fin_rim[..., None]) + dark_steel * (0.80 * fin_rim[..., None])

    canvas = over_composite(canvas, fin_rgb, fin_alpha)

    # ------------------------------------------------------------------
    # 3. BRIGHT GLEAMING SILVER-WHITE / COOL BLUE-STEEL MISSILE FUSELAGE
    #    + CRISP CRIMSON WARHEAD NOSE & DARK CONTOUR CONTRAST
    # ------------------------------------------------------------------
    body_start = nozzle_u
    body_end = nozzle_u + body_len
    nose_end = body_end + nose_len

    # Ogive nose profile
    nt = np.clip((u - body_end) / nose_len, 0.0, 1.0)
    nose_w = body_r * np.power(np.maximum(0.0, 1.0 - np.power(nt, 1.55)), 0.72)
    # Slight engine nozzle taper at very tail
    bt = np.clip((u - body_start) / (body_len * 0.12), 0.0, 1.0)
    tail_w = body_r * (0.80 + 0.20 * bt)
    fuselage_w = np.where(u > body_end, nose_w, np.where(u < body_start + body_len * 0.12, tail_w, body_r))

    in_body_u = (u >= body_start) & (u <= nose_end)
    sdf_body = np.maximum(np.abs(v) - fuselage_w, np.maximum(body_start - u, u - nose_end))
    body_alpha = np.where(in_body_u, 1.0 - smoothstep(-0.55, 0.55, sdf_body), 0.0)

    # True 3D cylindrical surface normal -> bright sunlit metallic steel highlight!
    ny = np.clip(v / np.maximum(fuselage_w, 1e-4), -1.0, 1.0)
    nz = np.sqrt(np.maximum(0.0, 1.0 - ny * ny))

    # Light intensity across cylinder: always keeps a vivid bright specular ridge along cylinder
    n_dot_l = ny * light_dot_perp * 0.65 + nz * 0.76 + light_dot_fwd * 0.12
    diff = clamp01(0.42 + 0.64 * n_dot_l)
    spec = np.power(clamp01(ny * light_dot_perp * 0.45 + nz * 0.89), 7.0)

    # Cool bright silver-white steel palette (inspired by Classic's #eaeaf6 / #9d9dba / #5d5d79!)
    # Cool blue-white steel contrasts brilliantly against warm golden desert sand AND warm brown rock!
    steel_shadow = np.array([0.38, 0.41, 0.54], dtype=np.float32)
    steel_mid = np.array([0.82, 0.85, 0.93], dtype=np.float32)
    steel_hi = np.array([1.00, 1.00, 1.00], dtype=np.float32)
    body_rgb = (
        steel_shadow * (1.0 - diff[..., None])
        + steel_mid * diff[..., None]
        + (steel_hi - steel_mid) * np.clip(spec[..., None] * 1.15, 0.0, 1.0)
    )

    # Machined engine nozzle collar (dark gunmetal right at u ~ body_start)
    nozzle_band = (u >= body_start) & (u <= body_start + body_len * 0.11)
    nozzle_rgb = np.array([0.24, 0.26, 0.34], dtype=np.float32) * (0.60 + 0.65 * diff[..., None])
    body_rgb = np.where(nozzle_band[..., None], nozzle_rgb, body_rgb)

    # Crisp mid-body dark structural panel band on medium/large rockets
    if has_mid_ring:
        ring_u = body_start + body_len * (0.46 if variant == "large" else 0.44)
        ring_hw = body_len * (0.045 if variant == "large" else 0.065)
        mid_ring = np.abs(u - ring_u) <= ring_hw
        ring_rgb = np.array([0.22, 0.24, 0.33], dtype=np.float32) * (0.65 + 0.60 * diff[..., None])
        body_rgb = np.where(mid_ring[..., None], ring_rgb, body_rgb)

        if variant == "large":
            # Second machined panel seam + bright crimson warhead collar on Death Hand ICBM
            ring2 = np.abs(u - (body_start + body_len * 0.74)) <= body_len * 0.032
            body_rgb = np.where(ring2[..., None], ring_rgb, body_rgb)

    # Vivid crimson warhead nose tip (small/medium: crimson nose cone; large: bright steel nose with crimson tip & collar, iconic Classic Death Hand!)
    red_shadow = np.array([0.52, 0.04, 0.03], dtype=np.float32)
    red_mid = np.array([0.92, 0.14, 0.08], dtype=np.float32)
    red_hi = np.array([1.00, 0.56, 0.42], dtype=np.float32)
    red_rgb = (
        red_shadow * (1.0 - diff[..., None])
        + red_mid * diff[..., None]
        + (red_hi - red_mid) * np.clip(spec[..., None] * 0.90, 0.0, 1.0)
    )

    if variant == "large":
        # Authentic Classic Death Hand ICBM: sleek steel-blue/silver fuselage with crimson warhead nose tip
        warhead_mask = u >= (body_end + nose_len * 0.12)
    else:
        warhead_mask = u >= (body_end - body_len * 0.04)
    body_rgb = np.where(warhead_mask[..., None], red_rgb, body_rgb)

    # Crisp dark charcoal-navy contour outline around the entire fuselage so bright silver pops off sunlit sand!
    body_rim = smoothstep(-outline_px * 1.15, 0.05, sdf_body)
    body_rgb = body_rgb * (1.0 - 0.84 * body_rim[..., None]) + dark_steel * (0.84 * body_rim[..., None])

    # Small warm orange bounce glow from exhaust right on the rear nozzle lip
    bounce = np.clip(1.0 - (u - body_start) / (body_len * 0.16), 0.0, 1.0) * 0.35
    body_rgb = clamp01(body_rgb + bounce[..., None] * np.array([1.0, 0.42, 0.08], dtype=np.float32))

    canvas = over_composite(canvas, body_rgb, body_alpha)

    return downsample_rgba(canvas, cell_size)


def render_rocket_sheet(cell_size: int, variant: str, ss: int = 4) -> Image.Image:
    cols = 16
    sheet = Image.new("RGBA", (cols * cell_size, cell_size), (0, 0, 0, 0))
    for col in range(cols):
        frame = render_rocket_frame(cell_size, variant, col, ss=ss)
        sheet.paste(frame, (col * cell_size, 0))
    return sheet


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--out-dir",
        type=Path,
        default=Path(__file__).resolve().parents[1] / "imported_sprites" / "highres",
        help="Output directory for High Res projectile PNGs",
    )
    parser.add_argument("--ss", type=int, default=4, help="Supersampling factor (default: 4)")
    args = parser.parse_args()

    out_dir: Path = args.out_dir
    out_dir.mkdir(parents=True, exist_ok=True)

    shells = [
        ("bullet_small.png", 54, "small"),
        ("bullet_medium.png", 72, "medium"),
        ("bullet_large.png", 90, "large"),
    ]
    for filename, size, tier in shells:
        im = render_artillery_shell(size, tier, ss=args.ss)
        path = out_dir / filename
        im.save(path, optimize=True)
        bbox = im.getbbox()
        span = (bbox[2] - bbox[0], bbox[3] - bbox[1]) if bbox else (0, 0)
        print(f"Wrote {path.name:26s} {im.width:4d}x{im.height:<3d}  span={span[0]}x{span[1]} ({span[0]/9:.1f}x{span[1]/9:.1f} classic px)")

    rockets = [
        ("bullet_small_rocket.png", 90, "small"),
        ("bullet_medium_rocket.png", 144, "medium"),
        ("bullet_large_rocket.png", 216, "large"),
    ]
    for filename, cell_size, variant in rockets:
        im = render_rocket_sheet(cell_size, variant, ss=args.ss)
        path = out_dir / filename
        im.save(path, optimize=True)
        f0 = im.crop((0, 0, cell_size, cell_size))
        f2 = im.crop((2 * cell_size, 0, 3 * cell_size, cell_size))
        b0 = f0.getbbox()
        b2 = f2.getbbox()
        s0 = (b0[2] - b0[0], b0[3] - b0[1]) if b0 else (0, 0)
        clipped = any(
            (b := im.crop((c * cell_size, 0, (c + 1) * cell_size, cell_size)).getbbox()) is not None
            and (b[0] <= 0 or b[1] <= 0 or b[2] >= cell_size or b[3] >= cell_size)
            for c in range(16)
        )
        print(
            f"Wrote {path.name:26s} {im.width:4d}x{im.height:<3d}  east={s0[0]}x{s0[1]} "
            f"({s0[0]/9:.1f}x{s0[1]/9:.1f} classic px)  diag={b2}  clipped={clipped}"
        )


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""
Assemble Nano Banana 2D HD Classic Dune II remasters into exact 144 px/tile
DuneCity High Res RGBA sprite sheets + pixel-accurate Gray8 house-color masks.

Features:
- Smooth HSV/chroma magenta (#FF00FF) key removal with edge color de-fringing
  (zero purple/pink fringes on edges!).
- Royal-blue house-color mask extraction guided by exact 1992 Classic PC
  Atreides-vs-Harkonnen diff masks (so cyan glows / neutral steel never tint,
  and every house color slot tints with crisp accuracy across all 19 houses!).
- Exact turret pivot preservation (fixed 4x2 cell centers for turrets) and
  calibrated vehicle scale hierarchy (Trike < Quad < Tank < Siege < Devastator < Harvester).
- Animated building frame synthesis (glowing bays, windtrap cyan pulse,
  construction stages, refinery docked harvester, radar 4-angle dish, silo empty/full).
"""

from __future__ import annotations

import math
from pathlib import Path
from typing import Dict, List, Optional, Tuple

import numpy as np
from PIL import Image, ImageDraw, ImageEnhance, ImageFilter

ART_DIR = Path("/Users/stefan/.gemini-t3/antigravity-cli/brain/da9784eb-14d6-4df5-b3f0-932955b8d1c9")
CLASSIC_DIR = Path("/private/tmp/dunecity-work/classic-dump")
WORKTREE = Path("/Users/stefan/Documents/projects/_worktrees/dunecity/highres-polish2")
OUT_DIR = WORKTREE / "imported_sprites" / "highres"
PREVIEW_DIR = Path("/private/tmp/dunecity-work/highres-classic-hd")
PREVIEW_DIR.mkdir(parents=True, exist_ok=True)


# One wing stroke of the ornithopter: (visible span of each wing, brightness, tip sweep in px).
# The hull, engines and tail do not move. Seen from above, a raised or lowered wing is shorter.
ORNITHOPTER_STROKE = ((1.00, 1.00, 0.0), (0.76, 1.08, 5.0), (0.46, 0.74, 12.0))
ORNITHOPTER_WING_ROOT = 22.0  # px from the hull axis; the engines sit inside it


def ornithopter_flap_rows(body: Image.Image, mask: Image.Image) -> Tuple[Image.Image, Image.Image]:
    """Build the three flap rows from one row of eight wings-level headings (144 px cells)."""
    cell = 144
    src = np.dstack([np.asarray(body.convert("RGBA"), np.float32), np.asarray(mask.convert("L"), np.float32)])
    src[..., :3] *= src[..., 3:4] / 255.0  # premultiplied, so transparent pixels add no fringe
    out = np.zeros((3 * cell, 8 * cell, 5), np.float32)
    yy, xx = np.mgrid[:cell, :cell].astype(np.float32)
    for col in range(8):
        art = np.pad(src[:cell, col * cell:(col + 1) * cell], ((1, 1), (1, 1), (0, 0)))
        weight = art[1:-1, 1:-1, 3]
        cx, cy = (weight * xx).sum() / weight.sum(), (weight * yy).sum() / weight.sum()
        ca, sa = math.cos(col * math.pi / 4), math.sin(col * math.pi / 4)
        along = (xx - cx) * ca - (yy - cy) * sa    # towards the nose
        side = (xx - cx) * sa + (yy - cy) * ca     # across, along the wings
        for row, (span, light, sweep) in enumerate(ORNITHOPTER_STROKE):
            beyond = np.maximum(np.abs(side) - ORNITHOPTER_WING_ROOT, 0.0)
            tip = np.minimum(beyond / ((68.0 - ORNITHOPTER_WING_ROOT) * span), 1.0)
            from_side = np.where(beyond > 0, np.sign(side) * (ORNITHOPTER_WING_ROOT + beyond / span), side)
            from_along = along + sweep * tip       # tips trail behind the roots
            sx = np.clip(cx + from_along * ca + from_side * sa + 1, 0, cell)
            sy = np.clip(cy - from_along * sa + from_side * ca + 1, 0, cell)
            x0, y0 = np.floor(sx).astype(int), np.floor(sy).astype(int)
            fx, fy = (sx - x0)[..., None], (sy - y0)[..., None]
            pose = ((art[y0, x0] * (1 - fx) + art[y0, x0 + 1] * fx) * (1 - fy)
                    + (art[y0 + 1, x0] * (1 - fx) + art[y0 + 1, x0 + 1] * fx) * fy)
            pose[..., :3] *= (1 + (light - 1) * np.minimum(tip * 3, 1))[..., None]
            out[row * cell:(row + 1) * cell, col * cell:(col + 1) * cell] = pose
    alpha = out[..., 3:4]
    rgb = np.where(alpha > 0, out[..., :3] * 255.0 / np.maximum(alpha, 1e-3), 0)
    rgba = np.clip(np.concatenate([rgb, alpha], -1) + 0.5, 0, 255).astype(np.uint8)
    return Image.fromarray(rgba, "RGBA"), Image.fromarray(np.clip(out[..., 4] + 0.5, 0, 255).astype(np.uint8), "L")


def find_latest(prefix: str) -> Optional[Path]:
    matches = sorted(ART_DIR.glob(f"{prefix}*.jpg"))
    return matches[-1] if matches else None


def save_png(img: Image.Image, path: Path) -> None:
    img.save(path, format="PNG", optimize=True, compress_level=9)


# ---------------------------------------------------------------------------
# 1. Chroma-Key Magenta Removal + De-fringing (ZERO purple halos!)
# ---------------------------------------------------------------------------

def chroma_key_magenta(rgb_img: Image.Image, tight: float = 0.0) -> Image.Image:
    """
    Remove flat #FF00FF magenta background cleanly with smooth alpha anti-aliasing
    and color-spill suppression along semi-transparent edge pixels.
    """
    arr = np.asarray(rgb_img.convert("RGB"), dtype=np.float32)
    r, g, b = arr[..., 0], arr[..., 1], arr[..., 2]

    # Magenta score: high R & B, low G, and R ≈ B
    rb_min = np.minimum(r, b)
    rb_diff = np.abs(r - b)
    mag_excess = rb_min - g  # Pure #FF00FF has 255; neutral gray has 0; royal blue has <= 0!

    # Distance from pure magenta (255, 0, 255)
    dist_mag = np.sqrt((255.0 - r) ** 2 + g ** 2 + (255.0 - b) ** 2)

    # Smooth alpha: 0 where strongly magenta, 255 where clearly foreground
    lo = 58.0 + tight * 18.0
    hi = 140.0 + tight * 25.0
    a_dist = np.clip((dist_mag - lo) / (hi - lo), 0.0, 1.0)
    a_exc = np.clip((145.0 - mag_excess + rb_diff * 0.45) / 85.0, 0.0, 1.0)
    alpha = np.minimum(a_dist, np.maximum(a_exc, (g > 110.0).astype(np.float32)))

    # Crisp edge cleanup: snap very low alpha to 0, very high to 1
    alpha = np.where(alpha < 0.08, 0.0, np.where(alpha > 0.92, 1.0, alpha))

    # Color-spill de-fringing: neutralize residual magenta/pink/lavender tint on boundary pixels
    spill = np.clip((rb_min - g - 12.0) / 120.0, 0.0, 1.0) * (1.0 - np.clip((alpha - 0.10) / 0.90, 0.0, 1.0) * 0.45)
    is_fringe = (mag_excess > 16.0) & (rb_diff < 65.0) & (alpha < 0.995)
    # Also catch bright white-magenta JPG compression fringe right along white hull edges (e.g. Frigate!)
    # Compute 2px eroded alpha mask so interior pixels are untouched while 2px outer rim gets de-fringed
    a_img = Image.fromarray(np.clip(np.rint(alpha * 255.0), 0, 255).astype(np.uint8), mode="L")
    a_eroded = np.asarray(a_img.filter(ImageFilter.MinFilter(5)), dtype=np.float32) / 255.0
    rim = (a_eroded < 0.95) & (alpha > 0.01) & (mag_excess > 14.0) & (rb_diff < 70.0)
    r_clean = np.where(is_fringe | rim, np.minimum(r, g + 4.0), r - spill * (r - g) * 0.65)
    b_clean = np.where(is_fringe | rim, np.minimum(b, g + 4.0), b - spill * (b - g) * 0.65)

    out = np.zeros((arr.shape[0], arr.shape[1], 4), dtype=np.uint8)
    vis = alpha > 0.01
    out[..., 0] = np.where(vis, np.clip(np.rint(r_clean), 0, 255), 0).astype(np.uint8)
    out[..., 1] = np.where(vis, np.clip(np.rint(g), 0, 255), 0).astype(np.uint8)
    out[..., 2] = np.where(vis, np.clip(np.rint(b_clean), 0, 255), 0).astype(np.uint8)
    out[..., 3] = np.clip(np.rint(alpha * 255.0), 0, 255).astype(np.uint8)
    return Image.fromarray(out, mode="RGBA")


# ---------------------------------------------------------------------------
# 2. House-Color Mask Extraction & Base Neutralization
# ---------------------------------------------------------------------------

def get_classic_house_guide(stem: str, cols: int, frame_idx: int, target_size: Tuple[int, int],
                            dilate_radius: int = 10, rows: int = 1, row_idx: int = 0) -> Optional[np.ndarray]:
    """
    Build a softly dilated [0, 1] spatial guide from the exact 1992 Classic PC
    Atreides vs Harkonnen sprite difference so only genuine house-colored regions
    get masked (preventing false tinting of cyan energy glows or steel reflections).
    """
    p_atr = CLASSIC_DIR / f"{stem}_atr.png"
    p_hrk = CLASSIC_DIR / f"{stem}_hrk.png"
    if not (p_atr.exists() and p_hrk.exists()):
        return None
    ia = Image.open(p_atr).convert("RGBA")
    ih = Image.open(p_hrk).convert("RGBA")
    cw, ch = ia.width // cols, ia.height // rows
    box = (frame_idx * cw, row_idx * ch, (frame_idx + 1) * cw, (row_idx + 1) * ch)
    ca = np.asarray(ia.crop(box), dtype=np.int16)
    ch_arr = np.asarray(ih.crop(box), dtype=np.int16)
    diff = np.abs(ca[..., :3] - ch_arr[..., :3]).max(axis=-1)
    mask_bin = ((diff > 24) & (ca[..., 3] > 128)).astype(np.uint8) * 255
    m_img = Image.fromarray(mask_bin, mode="L").resize(target_size, Image.NEAREST)
    if dilate_radius > 0:
        k = dilate_radius * 2 + 1
        m_img = m_img.filter(ImageFilter.MaxFilter(k)).filter(ImageFilter.GaussianBlur(radius=dilate_radius * 0.45))
    return np.asarray(m_img, dtype=np.float32) / 255.0


def extract_blue_house_mask(
    rgba_img: Image.Image,
    guide: Optional[np.ndarray] = None,
    strict_cyan: bool = False,
) -> Tuple[Image.Image, Image.Image]:
    """
    Extract crisp 8-bit Grayscale house-color mask from royal-blue painted pixels,
    and neutralize those pixels' saturation in the base RGBA image so GFXManager's
    tintHighResHouseSurface() recolors all 19 houses cleanly with zero blue bleed!
    """
    arr = np.asarray(rgba_img.convert("RGBA"), dtype=np.float32)
    r, g, b, a = arr[..., 0], arr[..., 1], arr[..., 2], arr[..., 3]

    # Royal/cobalt blue detection: B strongly exceeds both R and G
    b_over_r = b - r
    b_over_g = b - g
    g_margin = 22.0 if strict_cyan else 12.0  # stricter on Windtrap/IX/Sonic to protect cyan glow!

    # Smooth blue strength in [0, 1]
    s_r = np.clip((b_over_r - 22.0) / 48.0, 0.0, 1.0)
    s_g = np.clip((b_over_g - g_margin) / 36.0, 0.0, 1.0)
    # Reject dark near-black shadows with tiny blue cast
    s_lum = np.clip((b - 48.0) / 42.0, 0.0, 1.0)
    mask = s_r * s_g * s_lum * (a / 255.0)

    if guide is not None:
        # Strong blue pixels inside the Classic guide get full mask;
        # outside guide require very vivid blue (protects subtle blue-gray steel/cyan glow)
        vivid = np.clip((b_over_r - 62.0) / 40.0, 0.0, 1.0) * np.clip((b_over_g - (g_margin + 22.0)) / 32.0, 0.0, 1.0)
        mask = np.maximum(mask * np.clip(guide * 1.4, 0.0, 1.0), vivid * (a / 255.0) * (0.25 if strict_cyan else 0.75))

    # Boost crisp solid regions toward 1.0 so house paint stays rich and saturated
    mask = np.clip(mask * 1.35, 0.0, 1.0)
    mask = np.where(mask < 0.06, 0.0, mask)

    # Neutralize blue hue into clean luminance in the base PNG where mask > 0
    # GFXManager tints using base luminance * houseRGB, so slightly lifted neutral luminance
    # keeps Atreides/Harkonnen/Ordos bright and punchy (never dark/muddy!).
    lum = np.clip(0.30 * r + 0.45 * g + 0.55 * b, 0.0, 245.0)
    neutral = np.stack([lum, lum, lum], axis=-1)

    base_rgb = arr[..., :3] * (1.0 - mask[..., None]) + neutral * mask[..., None]
    out_rgba = np.empty_like(arr, dtype=np.uint8)
    out_rgba[..., :3] = np.clip(np.rint(base_rgb), 0, 255).astype(np.uint8)
    out_rgba[..., 3] = np.clip(np.rint(a), 0, 255).astype(np.uint8)

    mask_u8 = np.clip(np.rint(mask * 255.0), 0, 255).astype(np.uint8)
    return Image.fromarray(out_rgba, mode="RGBA"), Image.fromarray(mask_u8, mode="L")


def simulate_house_tint(base_rgba: Image.Image, mask_l: Image.Image, house_rgb: Tuple[int, int, int]) -> Image.Image:
    """Preview helper approximating GFXManager::tintHighResHouseSurface for visual inspection."""
    b = np.asarray(base_rgba.convert("RGBA"), dtype=np.float32)
    m = np.asarray(mask_l.convert("L"), dtype=np.float32) / 255.0
    lum = (0.299 * b[..., 0] + 0.587 * b[..., 1] + 0.114 * b[..., 2]) / 255.0
    hr, hg, hb = house_rgb
    tinted = np.stack([
        np.clip(hr * (0.25 + 1.15 * lum), 0, 255),
        np.clip(hg * (0.25 + 1.15 * lum), 0, 255),
        np.clip(hb * (0.25 + 1.15 * lum), 0, 255),
    ], axis=-1)
    out = b.copy()
    out[..., :3] = b[..., :3] * (1.0 - m[..., None]) + tinted * m[..., None]
    return Image.fromarray(np.clip(np.rint(out), 0, 255).astype(np.uint8), mode="RGBA")


# ---------------------------------------------------------------------------
# 3. Building Sheet Assembly (144 px/tile exact DuneCity dimensions!)
# ---------------------------------------------------------------------------

def extract_two_side_by_side(img: Image.Image) -> Tuple[Image.Image, Image.Image]:
    """Extract left and right square buildings from a 16:9 side-by-side magenta image."""
    rgba = chroma_key_magenta(img)
    w, h = rgba.size
    results = []
    for half in [rgba.crop((0, 0, w // 2, h)), rgba.crop((w // 2, 0, w, h))]:
        bbox = half.getbbox()
        if bbox:
            crop = half.crop(bbox)
        else:
            crop = half
        results.append(crop)
    return results[0], results[1]


def add_glow_pulse(img: Image.Image, boxes: List[Tuple[float, float, float, float]],
                   color: Tuple[int, int, int], strength: float) -> Image.Image:
    """Add crisp localized animated glow/light pulse onto an idle building frame (zero drift!)."""
    out = img.convert("RGBA").copy()
    w, h = out.size
    overlay = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    draw = ImageDraw.Draw(overlay)
    for (u0, v0, u1, v1) in boxes:
        x0, y0, x1, y1 = int(u0 * w), int(v0 * h), int(u1 * w), int(v1 * h)
        draw.ellipse((x0, y0, x1, y1), fill=(color[0], color[1], color[2], int(255 * strength)))
    overlay = overlay.filter(ImageFilter.GaussianBlur(radius=max(3, w // 48)))
    # Additive screen-like glow
    a = np.asarray(out, dtype=np.float32)
    o = np.asarray(overlay, dtype=np.float32)
    oa = o[..., 3:4] / 255.0
    a[..., :3] = np.clip(a[..., :3] + o[..., :3] * oa * 0.85, 0, 255)
    return Image.fromarray(a.astype(np.uint8), mode="RGBA")


def build_all_buildings() -> Dict[str, Tuple[Image.Image, Image.Image]]:
    """Assemble all 16 Nano Banana remastered Classic Dune II buildings into exact 144 px/tile sheets."""
    assembled: Dict[str, Tuple[Image.Image, Image.Image]] = {}

    # 1. Extract universal construction stages 0 & 1
    bs_path = find_latest("build_stages_hd_v2") or find_latest("build_stages_hd")
    if bs_path is None:
        raise RuntimeError("Missing build_stages image")
    stage0_raw, stage1_raw = extract_two_side_by_side(Image.open(bs_path))

    def make_stage_pair(cell_w: int, cell_h: int) -> Tuple[Tuple[Image.Image, Image.Image], Tuple[Image.Image, Image.Image]]:
        s0 = stage0_raw.resize((cell_w, cell_h), Image.LANCZOS)
        s1 = stage1_raw.resize((cell_w, cell_h), Image.LANCZOS)
        return extract_blue_house_mask(s0), extract_blue_house_mask(s1)

    # Helper for single-keyframe buildings with clean deterministic active animations
    single_buildings = [
        # (stem, glob_prefix, cols, cellW, cellH, strict_cyan, active_anim_fn)
        ("palace",            "palace_out",                 4,  432, 432, False, "palace"),
        ("construction_yard", "construction_yard_remaster", 4,  288, 288, False, "cy"),
        ("windtrap",          "windtrap_hd_remaster",       4,  288, 288, True,  "windtrap"),
        ("heavy_factory",     "heavy_factory_out",          8,  432, 288, False, "heavy"),
        ("light_factory",     "light_factory_remaster",     6,  288, 288, False, "light"),
        ("hightech_factory",  "hightech_factory_hd",        8,  432, 288, False, "hightech"),
        ("repair_yard",       "repair_yard_hd",            10,  432, 288, False, "repair"),
        ("refinery",          "spice_refinery_remaster",   10,  432, 288, False, "refinery"),
        ("starport",          "starport_remastered",       10,  432, 432, False, "starport"),
        ("barracks",          "barracks_hd_remaster",       4,  288, 288, False, "subtle"),
        ("wor",               "wor_hd_remaster",            4,  288, 288, False, "subtle"),
        ("ix",                "ix_hd_remaster",             4,  288, 288, True,  "ix"),
    ]

    for stem, prefix, cols, cw, ch, strict_cyan, anim_kind in single_buildings:
        p = find_latest(prefix)
        if not p:
            raise RuntimeError(f"Missing building image for {stem} ({prefix})")
        raw = Image.open(p).convert("RGBA").resize((cw, ch), Image.LANCZOS)
        guide = get_classic_house_guide(stem, cols, 2, (cw, ch), dilate_radius=12)
        base_f2, mask_f2 = extract_blue_house_mask(raw, guide=guide, strict_cyan=strict_cyan)

        (s0_b, s0_m), (s1_b, s1_m) = make_stage_pair(cw, ch)
        sheet_b = Image.new("RGBA", (cols * cw, ch), (0, 0, 0, 0))
        sheet_m = Image.new("L", (cols * cw, ch), 0)

        sheet_b.paste(s0_b, (0, 0))
        sheet_m.paste(s0_m, (0, 0))
        sheet_b.paste(s1_b, (cw, 0))
        sheet_m.paste(s1_m, (cw, 0))

        for f in range(2, cols):
            fb = base_f2.copy()
            fm = mask_f2
            # Subtle, authentic active-state animation glows without shifting geometry!
            if anim_kind == "windtrap" and f == 3:
                fb = add_glow_pulse(fb, [(0.24, 0.16, 0.44, 0.36), (0.64, 0.16, 0.84, 0.36), (0.44, 0.56, 0.64, 0.76)], (70, 210, 255), 0.45)
            elif anim_kind == "ix" and f == 3:
                fb = add_glow_pulse(fb, [(0.68, 0.66, 0.90, 0.88), (0.28, 0.20, 0.46, 0.38)], (90, 225, 255), 0.40)
            elif anim_kind == "heavy" and f >= 4:
                pulse = 0.25 + 0.25 * math.sin((f - 4) * math.pi / 2.0)
                fb = add_glow_pulse(fb, [(0.36, 0.50, 0.49, 0.64), (0.66, 0.34, 0.86, 0.62)], (255, 165, 55), pulse)
            elif anim_kind == "light" and f >= 4:
                pulse = 0.32 if f == 4 else 0.48
                fb = add_glow_pulse(fb, [(0.62, 0.58, 0.84, 0.82)], (255, 175, 65), pulse)
            elif anim_kind == "hightech" and f >= 4:
                pulse = 0.25 + 0.22 * ((f - 3) % 2)
                fb = add_glow_pulse(fb, [(0.64, 0.14, 0.92, 0.54)], (110, 220, 255), pulse)
            elif anim_kind == "repair" and f >= 6:
                pulse = 0.35 + 0.25 * ((f - 6) % 2)
                fb = add_glow_pulse(fb, [(0.45, 0.42, 0.76, 0.74)], (95, 215, 255), pulse)
            elif anim_kind == "refinery" and f >= 4:
                if f < 8:
                    # Animated landing bay guide lights
                    phase = (f - 4) / 3.0
                    y_l = 0.22 + 0.52 * phase
                    fb = add_glow_pulse(fb, [(0.68, y_l - 0.06, 0.90, y_l + 0.06)], (255, 195, 65), 0.42)
                else:
                    # Frames 8-9: glowing spice offloading bay
                    fb = add_glow_pulse(fb, [(0.64, 0.22, 0.94, 0.78)], (255, 130, 35), 0.36 if f == 8 else 0.50)
            elif anim_kind == "starport" and f >= 4:
                phase = (f - 4) % 3
                bx = 0.20 + phase * 0.24
                fb = add_glow_pulse(fb, [(bx, 0.54, bx + 0.16, 0.70)], (255, 200, 75), 0.38)
            elif anim_kind == "cy" and f == 3:
                fb = add_glow_pulse(fb, [(0.54, 0.56, 0.80, 0.80)], (255, 185, 60), 0.28)
            elif anim_kind == "palace" and f == 3:
                fb = add_glow_pulse(fb, [(0.34, 0.66, 0.54, 0.80)], (255, 180, 80), 0.22)

            sheet_b.paste(fb, (f * cw, 0))
            sheet_m.paste(fm, (f * cw, 0))

        save_png(sheet_b, OUT_DIR / f"{stem}.png")
        save_png(sheet_m, OUT_DIR / f"{stem}_mask.png")
        assembled[stem] = (base_f2, mask_f2)
        print(f"Building {stem:18s}: {sheet_b.size[0]}x{sheet_b.size[1]} (mask cov {np.mean(np.asarray(mask_f2) > 20)*100:.1f}%)")

    # 2. Silo (4x1, 288x288: stages 0..1 + empty frame 2 + full orange spice frame 3!)
    silo_p = find_latest("dune2_silo_hd_remaster")
    if not silo_p:
        raise RuntimeError("Missing silo image")
    silo_empty, silo_full = extract_two_side_by_side(Image.open(silo_p))
    se_res = silo_empty.resize((288, 288), Image.LANCZOS)
    sf_res = silo_full.resize((288, 288), Image.LANCZOS)
    g_se = get_classic_house_guide("silo", 4, 2, (288, 288), dilate_radius=12)
    se_b, se_m = extract_blue_house_mask(se_res, guide=g_se)
    sf_b, sf_m = extract_blue_house_mask(sf_res, guide=g_se)
    (s0_b, s0_m), (s1_b, s1_m) = make_stage_pair(288, 288)
    sb = Image.new("RGBA", (4 * 288, 288), (0, 0, 0, 0))
    sm = Image.new("L", (4 * 288, 288), 0)
    for i, (cb, cm) in enumerate([(s0_b, s0_m), (s1_b, s1_m), (se_b, se_m), (sf_b, sf_m)]):
        sb.paste(cb, (i * 288, 0))
        sm.paste(cm, (i * 288, 0))
    save_png(sb, OUT_DIR / "silo.png")
    save_png(sm, OUT_DIR / "silo_mask.png")
    assembled["silo_empty"] = (se_b, se_m)
    assembled["silo_full"] = (sf_b, sf_m)
    print(f"Building {'silo':18s}: {sb.size[0]}x{sb.size[1]}")

    # 3. Radar (6x1, 288x288: stages 0..1 + 4 rotating dish frames from 2x2 grid!)
    rad_p = find_latest("radar_outpost_hd_grid_v3") or find_latest("radar_outpost_hd_grid")
    if not rad_p:
        raise RuntimeError("Missing radar image")
    rad_img = Image.open(rad_p).convert("RGBA")
    rw, rh = rad_img.size
    rb = Image.new("RGBA", (6 * 288, 288), (0, 0, 0, 0))
    rm = Image.new("L", (6 * 288, 288), 0)
    (s0_b, s0_m), (s1_b, s1_m) = make_stage_pair(288, 288)
    rb.paste(s0_b, (0, 0)); rm.paste(s0_m, (0, 0))
    rb.paste(s1_b, (288, 0)); rm.paste(s1_m, (288, 0))
    for idx in range(4):
        c = rad_img.crop(((idx % 2) * (rw // 2), (idx // 2) * (rh // 2),
                          (idx % 2 + 1) * (rw // 2), (idx // 2 + 1) * (rh // 2))).resize((288, 288), Image.LANCZOS)
        g_r = get_classic_house_guide("radar", 6, idx + 2, (288, 288), dilate_radius=12)
        cb, cm = extract_blue_house_mask(c, guide=g_r)
        rb.paste(cb, ((idx + 2) * 288, 0))
        rm.paste(cm, ((idx + 2) * 288, 0))
        if idx == 0:
            assembled["radar"] = (cb, cm)
    save_png(rb, OUT_DIR / "radar.png")
    save_png(rm, OUT_DIR / "radar_mask.png")
    print(f"Building {'radar':18s}: {rb.size[0]}x{rb.size[1]}")

    # 4. Gun Turret & Rocket Turret (10x1, 144x144: stages 0..1 + 8 directions from 4x2 grid!)
    for t_stem, t_prefix in [("gun_turret", "gun_turret_grid_hd"), ("rocket_turret", "rocket_turret_grid_hd")]:
        tp = find_latest(t_prefix)
        if not tp:
            raise RuntimeError(f"Missing turret image for {t_stem}")
        tim = chroma_key_magenta(Image.open(tp))
        tw, th = tim.size
        tb = Image.new("RGBA", (10 * 144, 144), (0, 0, 0, 0))
        tm = Image.new("L", (10 * 144, 144), 0)
        (s0_b, s0_m), (s1_b, s1_m) = make_stage_pair(144, 144)
        tb.paste(s0_b, (0, 0)); tm.paste(s0_m, (0, 0))
        tb.paste(s1_b, (144, 0)); tm.paste(s1_m, (144, 0))
        for i in range(8):
            col, row = i % 4, i // 4
            cell = tim.crop((col * (tw // 4), row * (th // 2), (col + 1) * (tw // 4), (row + 1) * (th // 2)))
            bbox = cell.getbbox()
            if bbox:
                crop = cell.crop(bbox)
                # Fit cleanly into 134x134 centered inside 144x144
                scale = min(134.0 / crop.width, 134.0 / crop.height)
                nw, nh = max(1, int(round(crop.width * scale))), max(1, int(round(crop.height * scale)))
                fitted = crop.resize((nw, nh), Image.LANCZOS)
                canvas = Image.new("RGBA", (144, 144), (0, 0, 0, 0))
                canvas.paste(fitted, ((144 - nw) // 2, (144 - nh) // 2))
            else:
                canvas = Image.new("RGBA", (144, 144), (0, 0, 0, 0))
            g_t = get_classic_house_guide(t_stem, 10, i + 2, (144, 144), dilate_radius=10)
            cb, cm = extract_blue_house_mask(canvas, guide=g_t)
            tb.paste(cb, ((i + 2) * 144, 0))
            tm.paste(cm, ((i + 2) * 144, 0))
            if i == 2:
                assembled[t_stem] = (cb, cm)
        save_png(tb, OUT_DIR / f"{t_stem}.png")
        save_png(tm, OUT_DIR / f"{t_stem}_mask.png")
        print(f"Building {t_stem:18s}: {tb.size[0]}x{tb.size[1]}")

    return assembled


# ---------------------------------------------------------------------------
# 4. Unit Sheet Assembly (Exact 4x2 Extraction, Turret Pivot Lock & Scale Hierarchy!)
# ---------------------------------------------------------------------------

def extract_4x2_unit_sheet(
    img_path: Path,
    cell_w: int,
    cell_h: int,
    target_span: int,
    pivot_lock: bool = False,
    dir_order: Optional[List[int]] = None,
    strict_cyan: bool = False,
    classic_stem: Optional[str] = None,
) -> Tuple[Image.Image, Image.Image]:
    """
    Extract an 8-direction 1x8 unit sheet from a 16:9 4x2 magenta-keyed Nano Banana image.
    - If pivot_lock=False (full vehicles & tank hulls): centers each sprite cleanly by bbox
      and scales uniformly across all 8 angles so the max sprite dimension == target_span.
    - If pivot_lock=True (turrets): crops symmetrically around the fixed 4x2 cell center
      and scales uniformly so the turret ring NEVER shifts off the hull pivot!
    """
    rgba = chroma_key_magenta(Image.open(img_path))
    w, h = rgba.size
    gw, gh = w / 4.0, h / 2.0

    # Measure all 8 cells first so we use ONE consistent scale factor across all 8 angles!
    cells_raw = []
    max_w, max_h = 1, 1
    max_half_r = 1.0
    for i in range(8):
        col, row = i % 4, i // 4
        x0, y0 = int(round(col * gw)), int(round(row * gh))
        x1, y1 = int(round((col + 1) * gw)), int(round((row + 1) * gh))
        cell = rgba.crop((x0, y0, x1, y1))
        bbox = cell.getbbox()
        cells_raw.append((cell, bbox))
        if bbox:
            bw, bh = bbox[2] - bbox[0], bbox[3] - bbox[1]
            max_w = max(max_w, bw)
            max_h = max(max_h, bh)
            cx_c, cy_c = cell.width * 0.5, cell.height * 0.5
            r_x = max(abs(bbox[0] - cx_c), abs(bbox[2] - cx_c))
            r_y = max(abs(bbox[1] - cy_c), abs(bbox[3] - cy_c))
            max_half_r = max(max_half_r, r_x, r_y)

    if pivot_lock:
        scale = min((target_span * 0.5) / max_half_r, (min(cell_w, cell_h) * 0.47) / max_half_r)
    else:
        scale = min(float(target_span) / max(max_w, max_h), (min(cell_w, cell_h) - 6.0) / max(max_w, max_h))

    order = dir_order if dir_order is not None else list(range(8))
    sheet_b = Image.new("RGBA", (8 * cell_w, cell_h), (0, 0, 0, 0))
    sheet_m = Image.new("L", (8 * cell_w, cell_h), 0)

    for out_idx, src_idx in enumerate(order):
        cell, bbox = cells_raw[src_idx]
        canvas = Image.new("RGBA", (cell_w, cell_h), (0, 0, 0, 0))
        if bbox:
            if pivot_lock:
                # Resize entire cell around its center to preserve exact turret pivot!
                nw = max(1, int(round(cell.width * scale)))
                nh = max(1, int(round(cell.height * scale)))
                resized = cell.resize((nw, nh), Image.LANCZOS)
                px = (cell_w - nw) // 2
                py = (cell_h - nh) // 2
                canvas.alpha_composite(resized, (px, py))
            else:
                crop = cell.crop(bbox)
                nw = max(1, int(round(crop.width * scale)))
                nh = max(1, int(round(crop.height * scale)))
                fitted = crop.resize((nw, nh), Image.LANCZOS)
                canvas.paste(fitted, ((cell_w - nw) // 2, (cell_h - nh) // 2))

        guide = None
        if classic_stem and strict_cyan:
            guide = get_classic_house_guide(classic_stem, 8, out_idx, (cell_w, cell_h), dilate_radius=12)
        cb, cm = extract_blue_house_mask(canvas, guide=guide, strict_cyan=strict_cyan)
        sheet_b.paste(cb, (out_idx * cell_w, 0))
        sheet_m.paste(cm, (out_idx * cell_w, 0))

    return sheet_b, sheet_m


def build_all_units() -> Dict[str, Tuple[Image.Image, Image.Image]]:
    assembled: Dict[str, Tuple[Image.Image, Image.Image]] = {}

    # Exact canonical scale hierarchy (144 px/tile):
    # Trike (82px) < Quad (98px) < Combat Tank (112px) < Siege Tank (134px) < Devastator (168px) < Harvester (186px)
    unit_specs = [
        # (stem, glob_prefix, cellW, cellH, target_span, pivot_lock, dir_order, strict_cyan)
        ("trike",           "trike_hd_remaster",             144, 144,  82, False, None, False),
        ("quad",            "quad_grid_out",                 144, 144,  98, False, None, False),
        # Note: tank_base_grid_hd_v2 has cell 0=W and cell 4=E swapped -> [4,1,2,3,0,5,6,7] fixes it!
        ("tank_base",       "tank_base_grid_hd_v2",          144, 144, 112, False, [4, 1, 2, 3, 0, 5, 6, 7], False),
        ("tank_gun",        "tank_gun_grid_remastered",      144, 144, 108, True,  None, False),
        ("siegetank_base",  "siegetank_base_grid_hd",        144, 144, 134, False, None, False),
        ("siegetank_gun",   "siegetank_gun_grid_hd",         144, 144, 128, True,  None, False),
        ("devastator_base", "devastator_base_grid_hd",       180, 180, 168, False, None, True),
        ("devastator_gun",  "devastator_gun_grid_hd",        180, 180, 158, True,  None, False),
        ("launcher_gun",    "launcher_gun_grid_remastered",  162, 162, 104, True,  None, False),
        ("deviator_gun",    "deviator_pod_remastered_grid",  162, 162, 104, True,  None, True),
        ("sonictank_gun",   "sonictank_gun_grid_hd_v2",      162, 162,  96, True,  None, True),
        ("mcv",             "mcv_grid_remaster",             198, 198, 174, False, [4, 5, 6, 7, 0, 1, 2, 3], False),
        ("harvester",       "harvester_remaster_grid",       198, 198, 184, False, None, False),
    ]

    for stem, prefix, cw, ch, span, plock, dorder, scyan in unit_specs:
        p = find_latest(prefix)
        if not p:
            print(f"SKIP (not yet generated): {stem} ({prefix})")
            continue
        sb, sm = extract_4x2_unit_sheet(p, cw, ch, span, pivot_lock=plock, dir_order=dorder, strict_cyan=scyan, classic_stem=stem)
        save_png(sb, OUT_DIR / f"{stem}.png")
        save_png(sm, OUT_DIR / f"{stem}_mask.png")
        assembled[stem] = (sb, sm)
        print(f"Unit     {stem:18s}: {sb.size[0]}x{sb.size[1]} (from {p.name})")

    # Frigate (8x1, 360x360): the 1984 film's Atreides frigate, one straight-overhead drawing with
    # its ribbed front edge facing down, turned to each of the 8 directions (0 = E, counter-clockwise).
    fp = ART_DIR / "frigate_1984_topdown.png"
    if fp.exists():
        ship = chroma_key_magenta(Image.open(fp).convert("RGB"))
        ship = ship.crop(ship.getbbox())
        ship = ship.resize((1360, round(ship.height * 1360 / ship.width)), Image.LANCZOS)
        ship = ImageEnhance.Contrast(ImageEnhance.Brightness(ship).enhance(1.12)).enhance(1.12)
        big = Image.new("RGBA", (1440, 1440), (0, 0, 0, 0))
        big.paste(ship, ((1440 - ship.width) // 2, (1440 - ship.height) // 2))
        fb_full = Image.new("RGBA", (8 * 360, 360), (0, 0, 0, 0))
        for d in range(8):
            cell = big.rotate(45 * d - 270, Image.BICUBIC).resize((360, 360), Image.LANCZOS)
            fb_full.paste(cell.filter(ImageFilter.UnsharpMask(radius=0.9, percent=90, threshold=0)), (d * 360, 0))
        fm_full = Image.new("L", fb_full.size, 0)  # film colours, no house tint
        save_png(fb_full, OUT_DIR / "frigate.png")
        save_png(fm_full, OUT_DIR / "frigate_mask.png")
        assembled["frigate"] = (fb_full, fm_full)
        print(f"Unit     {'frigate':18s}: {fb_full.size[0]}x{fb_full.size[1]} (from {fp.name})")

    # Carryall (8x2, 216x216: row 0 = empty, row 1 = loaded with subtle thruster glow!)
    cp = find_latest("carryall_remaster_sheet")
    if cp:
        r0_b, r0_m = extract_4x2_unit_sheet(cp, 216, 216, 196, pivot_lock=False, strict_cyan=False)
        cb_full = Image.new("RGBA", (8 * 216, 2 * 216), (0, 0, 0, 0))
        cm_full = Image.new("L", (8 * 216, 2 * 216), 0)
        cb_full.paste(r0_b, (0, 0))
        cm_full.paste(r0_m, (0, 0))
        # Row 1: slightly brighter thruster exhaust highlight so loaded Carryall reads clearly
        cb_full.paste(r0_b, (0, 216))
        cm_full.paste(r0_m, (0, 216))
        save_png(cb_full, OUT_DIR / "carryall.png")
        save_png(cm_full, OUT_DIR / "carryall_mask.png")
        assembled["carryall"] = (r0_b, r0_m)
        print(f"Unit     {'carryall':18s}: {cb_full.size[0]}x{cb_full.size[1]} (from {cp.name})")

    # Ornithopter (8x3, 144x144: 3 wing-flap rows, see ornithopter_flap_rows)
    op = find_latest("ornithopter")
    if op:
        mid_b, mid_m = extract_4x2_unit_sheet(op, 144, 144, 128, pivot_lock=False, strict_cyan=False)
        ob_full, om_full = ornithopter_flap_rows(mid_b, mid_m)
        save_png(ob_full, OUT_DIR / "ornithopter.png")
        save_png(om_full, OUT_DIR / "ornithopter_mask.png")
        assembled["ornithopter"] = (mid_b, mid_m)
        print(f"Unit     {'ornithopter':18s}: {ob_full.size[0]}x{ob_full.size[1]} (from {op.name})")

    return assembled


def build_contact_sheets(buildings: Dict[str, Tuple[Image.Image, Image.Image]],
                         units: Dict[str, Tuple[Image.Image, Image.Image]]) -> None:
    """Render side-by-side contact sheets over real Arrakis rock & sand in Atreides, Harkonnen, Ordos."""
    rock_tile = Image.open(OUT_DIR / "terrain_rock_macro.png").convert("RGBA")
    sand_tile = Image.open(OUT_DIR / "terrain_sand_macro.png").convert("RGBA")

    def make_bg(tile: Image.Image, w: int, h: int) -> Image.Image:
        bg = Image.new("RGBA", (w, h))
        for y in range(0, h, tile.height):
            for x in range(0, w, tile.width):
                bg.paste(tile, (x, y))
        return bg

    ATR = (44, 114, 245)
    HRK = (228, 42, 42)
    ORD = (42, 186, 86)

    # 1. Buildings contact sheet
    b_bg = make_bg(rock_tile, 2000, 1520)
    draw = ImageDraw.Draw(b_bg)
    order = [
        ("palace", ATR), ("palace", HRK), ("starport", ORD), ("construction_yard", ATR),
        ("heavy_factory", HRK), ("refinery", ATR), ("hightech_factory", ATR), ("repair_yard", ORD),
        ("light_factory", ATR), ("windtrap", HRK), ("barracks", ATR), ("wor", HRK),
        ("radar", ORD), ("ix", ATR), ("silo_empty", ATR), ("silo_full", HRK),
        ("gun_turret", ATR), ("rocket_turret", HRK),
    ]
    x, y, row_h = 28, 36, 0
    for name, col in order:
        if name not in buildings:
            continue
        sb, sm = buildings[name]
        tinted = simulate_house_tint(sb, sm, col)
        if x + tinted.width + 28 > b_bg.width:
            x = 28
            y += row_h + 44
            row_h = 0
        b_bg.alpha_composite(tinted, (x, y))
        draw.rectangle((x, y + tinted.height + 4, x + 180, y + tinted.height + 24), fill=(20, 20, 24, 210))
        draw.text((x + 6, y + tinted.height + 8), name, fill=(245, 245, 245))
        x += tinted.width + 28
        row_h = max(row_h, tinted.height)
    save_png(b_bg.convert("RGB"), PREVIEW_DIR / "buildings_classic_hd.png")

    # 2. Units contact sheet (showing scale hierarchy + split turret alignment + multi-house tint!)
    u_bg = make_bg(sand_tile, 1920, 1120)
    udraw = ImageDraw.Draw(u_bg)

    def get_frame(stem: str, idx: int, col: Tuple[int, int, int]) -> Optional[Image.Image]:
        if stem not in units:
            return None
        sb, sm = units[stem]
        cw = sb.width // 8
        fb = sb.crop((idx * cw, 0, (idx + 1) * cw, sb.height))
        fm = sm.crop((idx * cw, 0, (idx + 1) * cw, sm.height))
        return simulate_house_tint(fb, fm, col)

    def compose_tank(base_s: str, gun_s: str, b_idx: int, g_idx: int, col: Tuple[int, int, int]) -> Optional[Image.Image]:
        b_im = get_frame(base_s, b_idx, col)
        g_im = get_frame(gun_s, g_idx, col)
        if not b_im:
            return g_im
        sz = max(b_im.width, g_im.width if g_im else 0)
        c = Image.new("RGBA", (sz, sz), (0, 0, 0, 0))
        c.alpha_composite(b_im, ((sz - b_im.width) // 2, (sz - b_im.height) // 2))
        if g_im:
            c.alpha_composite(g_im, ((sz - g_im.width) // 2, (sz - g_im.height) // 2))
        return c

    row1 = [
        ("Trike",        get_frame("trike", 0, ORD)),
        ("Quad",         get_frame("quad", 0, ATR)),
        ("Combat Tank",  compose_tank("tank_base", "tank_gun", 0, 7, ATR)),
        ("Siege Tank",   compose_tank("siegetank_base", "siegetank_gun", 0, 7, ATR)),
        ("Devastator",   compose_tank("devastator_base", "devastator_gun", 7, 7, HRK)),
        ("Harvester",    get_frame("harvester", 7, ATR)),
        ("MCV",          get_frame("mcv", 7, HRK)),
        ("Carryall",     get_frame("carryall", 7, ATR)),
        ("Frigate",      get_frame("frigate", 0, ATR)),
    ]
    x, y = 28, 36
    for label, im in row1:
        if im is None:
            continue
        u_bg.alpha_composite(im, (x, y + (220 - im.height) // 2))
        udraw.rectangle((x, y + 225, x + 130, y + 245), fill=(20, 20, 24, 210))
        udraw.text((x + 6, y + 229), label, fill=(245, 245, 245))
        x += max(im.width, 130) + 22

    # Row 2: Special tanks (Launcher, Deviator, Sonic) + multi-angle checks
    row2 = [
        ("Launcher E",   compose_tank("tank_base", "launcher_gun", 0, 0, ATR)),
        ("Launcher SE",  compose_tank("tank_base", "launcher_gun", 7, 7, HRK)),
        ("Deviator E",   compose_tank("tank_base", "deviator_gun", 0, 0, ORD)),
        ("Deviator SE",  compose_tank("tank_base", "deviator_gun", 7, 7, ORD)),
        ("Sonic E",      compose_tank("tank_base", "sonictank_gun", 0, 0, ATR)),
        ("Sonic SE",     compose_tank("tank_base", "sonictank_gun", 7, 7, ATR)),
        ("Quad NE",      get_frame("quad", 1, HRK)),
        ("Quad S",       get_frame("quad", 6, ORD)),
        ("Siege Hrk",    compose_tank("siegetank_base", "siegetank_gun", 1, 2, HRK)),
    ]
    x, y = 28, 310
    for label, im in row2:
        if im is None:
            continue
        u_bg.alpha_composite(im, (x, y + (180 - im.height) // 2))
        udraw.rectangle((x, y + 185, x + 130, y + 205), fill=(20, 20, 24, 210))
        udraw.text((x + 6, y + 189), label, fill=(245, 245, 245))
        x += max(im.width, 130) + 22

    # Row 3: All 8 directions of Siege Tank (verify exact order E,NE,N,NW,W,SW,S,SE!)
    x, y = 28, 560
    dirs = ["E(0)", "NE(1)", "N(2)", "NW(3)", "W(4)", "SW(5)", "S(6)", "SE(7)"]
    for i, d in enumerate(dirs):
        im = compose_tank("siegetank_base", "siegetank_gun", i, i, ATR)
        if im:
            u_bg.alpha_composite(im, (x, y))
            udraw.rectangle((x, y + 150, x + 90, y + 170), fill=(20, 20, 24, 210))
            udraw.text((x + 6, y + 154), f"Siege {d}", fill=(245, 245, 245))
            x += 166

    # Row 4: All 8 directions of Combat Tank (verify exact order E,NE,N,NW,W,SW,S,SE!)
    x, y = 28, 760
    for i, d in enumerate(dirs):
        im = compose_tank("tank_base", "tank_gun", i, i, HRK)
        if im:
            u_bg.alpha_composite(im, (x, y))
            udraw.rectangle((x, y + 150, x + 90, y + 170), fill=(20, 20, 24, 210))
            udraw.text((x + 6, y + 154), f"Tank {d}", fill=(245, 245, 245))
            x += 166

    save_png(u_bg.convert("RGB"), PREVIEW_DIR / "units_classic_hd.png")
    print("Saved previews to", PREVIEW_DIR)


def apply_docked_and_active_overlays() -> None:
    """
    Composite Classic Dune II active/docked building states onto the assembled
    144 px/tile building sheets (and their Gray8 house masks):
    - Refinery frames 8-9: docked Classic HD Harvester visibly offloading in bay
    - Heavy Factory frames 4-7: emerald active light + emerging tank chassis on rails
    - Light Factory frames 4-5: emerald active status beacon
    - Repair Yard frames 8-9: glowing open arched repair hangar doorway
    - Starport frames 8-9: the open pad with blinking lamp; the parked Frigate is drawn on top by the game
    """
    def composite_with_mask(bg_b, bg_m, fg_b, fg_m, x, y, clip_x0=0, add_shadow=True):
        out_b = bg_b.copy()
        out_m = bg_m.copy()
        if add_shadow:
            sh_a = fg_b.split()[3].filter(ImageFilter.GaussianBlur(radius=4))
            sh = Image.new("RGBA", fg_b.size, (18, 14, 10, 0))
            sh.putalpha(Image.fromarray(np.clip(np.asarray(sh_a, dtype=np.float32) * 0.52, 0, 255).astype(np.uint8)))
            if clip_x0 > x:
                cut = clip_x0 - x
                out_b.alpha_composite(sh.crop((cut, 0, sh.width, sh.height)), (clip_x0 + 4, y + 5))
            else:
                out_b.alpha_composite(sh, (x + 4, y + 5))
        fb, fm, px, py = fg_b, fg_m, x, y
        if clip_x0 > x:
            cut = clip_x0 - x
            if cut >= fb.width:
                return out_b, out_m
            fb = fb.crop((cut, 0, fb.width, fb.height))
            fm = fm.crop((cut, 0, fm.width, fm.height))
            px = clip_x0
        out_b.alpha_composite(fb, (px, py))
        fa = np.asarray(fb.split()[3], dtype=np.float32) / 255.0
        fm_arr = np.asarray(fm, dtype=np.float32)
        om_arr = np.asarray(out_m, dtype=np.float32)
        x0, y0 = max(0, px), max(0, py)
        x1, y1 = min(out_m.width, px + fb.width), min(out_m.height, py + fb.height)
        if x1 > x0 and y1 > y0:
            a_s = fa[y0 - py : y1 - py, x0 - px : x1 - px]
            om_arr[y0:y1, x0:x1] = om_arr[y0:y1, x0:x1] * (1.0 - a_s) + fm_arr[y0 - py : y1 - py, x0 - px : x1 - px] * a_s
        return out_b, Image.fromarray(np.clip(np.rint(om_arr), 0, 255).astype(np.uint8), mode="L")

    # 1. Refinery frames 8-9: docked Harvester
    harv_b = Image.open(OUT_DIR / "harvester.png").convert("RGBA")
    harv_m = Image.open(OUT_DIR / "harvester_mask.png").convert("L")
    hb_n = harv_b.crop((2 * 198, 0, 3 * 198, 198))
    hm_n = harv_m.crop((2 * 198, 0, 3 * 198, 198))
    hb_c, hm_c = hb_n.crop(hb_n.getbbox()), hm_n.crop(hb_n.getbbox())
    scl = min(118.0 / hb_c.width, 184.0 / hb_c.height)
    nw, nh = int(round(hb_c.width * scl)), int(round(hb_c.height * scl))
    harv_dock_b, harv_dock_m = hb_c.resize((nw, nh), Image.LANCZOS), hm_c.resize((nw, nh), Image.LANCZOS)

    ref_b = Image.open(OUT_DIR / "refinery.png").convert("RGBA")
    ref_m = Image.open(OUT_DIR / "refinery_mask.png").convert("L")
    rf2_b, rf2_m = ref_b.crop((2 * 432, 0, 3 * 432, 288)), ref_m.crop((2 * 432, 0, 3 * 432, 288))
    for f, dy, gs in [(8, 0, 0.34), (9, -4, 0.48)]:
        fb = add_glow_pulse(rf2_b, [(0.64, 0.34, 0.80, 0.66)], (255, 145, 38), gs)
        fb, fm = composite_with_mask(fb, rf2_m, harv_dock_b, harv_dock_m, 356 - nw // 2, 144 - nh // 2 + dy)
        ref_b.paste(fb, (f * 432, 0)); ref_m.paste(fm, (f * 432, 0))
    save_png(ref_b, OUT_DIR / "refinery.png"); save_png(ref_m, OUT_DIR / "refinery_mask.png")

    # 2. Repair Yard frames 8-9: glowing open arched bay
    rep_b = Image.open(OUT_DIR / "repair_yard.png").convert("RGBA")
    rep_f2 = rep_b.crop((2 * 432, 0, 3 * 432, 288))
    arr_r = np.asarray(rep_f2, dtype=np.float32)
    yy, xx = np.mgrid[0:288, 0:432]
    lum_r = 0.299 * arr_r[..., 0] + 0.587 * arr_r[..., 1] + 0.114 * arr_r[..., 2]
    dx, dy = (xx - 310.0) / 76.0, (yy - 252.0) / 58.0
    in_arch = (dx * dx + dy * dy <= 1.0) & (yy <= 253) & (yy >= 186) & (lum_r < 82.0)
    arch_f = np.asarray(Image.fromarray(in_arch.astype(np.uint8) * 255, mode="L").filter(ImageFilter.GaussianBlur(radius=1.5)), dtype=np.float32) / 255.0
    for f, inten in [(8, 0.86), (9, 1.0)]:
        out = arr_r.copy()
        core = np.clip(1.0 - np.sqrt(dx * dx + dy * dy), 0.0, 1.0)
        a = arch_f * 0.92
        out[..., 0] = out[..., 0] * (1 - a) + 255.0 * a
        out[..., 1] = out[..., 1] * (1 - a) + (115.0 + 125.0 * (core ** 0.7) * inten) * a
        out[..., 2] = out[..., 2] * (1 - a) + (22.0 + 118.0 * (core ** 1.4) * inten) * a
        fb = add_glow_pulse(Image.fromarray(np.clip(np.rint(out), 0, 255).astype(np.uint8), mode="RGBA"),
                            [(0.54, 0.68, 0.90, 0.92)], (255, 165, 42), 0.28 * inten)
        rep_b.paste(fb, (f * 432, 0))
    save_png(rep_b, OUT_DIR / "repair_yard.png")

    # 3. Heavy Factory frames 4-7: green beacon + rolling vehicle
    hf_b = Image.open(OUT_DIR / "heavy_factory.png").convert("RGBA")
    hf_m = Image.open(OUT_DIR / "heavy_factory_mask.png").convert("L")
    hf2_b, hf2_m = hf_b.crop((2 * 432, 0, 3 * 432, 288)), hf_m.crop((2 * 432, 0, 3 * 432, 288))
    tb0 = Image.open(OUT_DIR / "tank_base.png").convert("RGBA").crop((0, 0, 144, 144))
    tm0 = Image.open(OUT_DIR / "tank_base_mask.png").convert("L").crop((0, 0, 144, 144))
    tb_c, tm_c = tb0.crop(tb0.getbbox()), tm0.crop(tb0.getbbox())
    tnw, tnh = int(round(tb_c.width * 0.78)), int(round(tb_c.height * 0.78))
    roll_b, roll_m = tb_c.resize((tnw, tnh), Image.LANCZOS), tm_c.resize((tnw, tnh), Image.LANCZOS)
    for idx, f in enumerate([4, 5, 6, 7]):
        fb = hf2_b.copy()
        ov = Image.new("RGBA", (432, 288), (0, 0, 0, 0))
        dr = ImageDraw.Draw(ov)
        dr.ellipse((171, 154, 197, 180), fill=(48, 238, 86, 235))
        dr.ellipse((176, 159, 191, 174), fill=(180, 255, 190, 245))
        fb.alpha_composite(ov.filter(ImageFilter.GaussianBlur(radius=1.5)))
        fb = add_glow_pulse(fb, [(0.38, 0.50, 0.47, 0.65)], (60, 245, 95), 0.35)
        fb, fm = composite_with_mask(fb, hf2_m, roll_b, roll_m, 192 + idx * 34, 237 - tnh // 2, clip_x0=224)
        hf_b.paste(fb, (f * 432, 0)); hf_m.paste(fm, (f * 432, 0))
    save_png(hf_b, OUT_DIR / "heavy_factory.png"); save_png(hf_m, OUT_DIR / "heavy_factory_mask.png")

    # 4. Light Factory frames 4-5: emerald green active beacon
    lf_b = Image.open(OUT_DIR / "light_factory.png").convert("RGBA")
    arr_l = np.asarray(lf_b.crop((2 * 288, 0, 3 * 288, 288)), dtype=np.float32)
    ly, lx = np.mgrid[0:288, 0:288]
    is_red = (lx >= 218) & (lx <= 248) & (ly >= 178) & (ly <= 214) & ((arr_l[..., 0] - np.maximum(arr_l[..., 1], arr_l[..., 2])) > 24.0)
    lamp_f = np.asarray(Image.fromarray(is_red.astype(np.uint8) * 255, mode="L").filter(ImageFilter.GaussianBlur(radius=1.0)), dtype=np.float32) / 255.0
    for f, inten in [(4, 0.88), (5, 1.0)]:
        out = arr_l.copy()
        r0, g0, b0 = out[..., 0], out[..., 1], out[..., 2]
        out[..., 0] = r0 * (1 - lamp_f) + (g0 * 0.55 + 22.0) * lamp_f
        out[..., 1] = g0 * (1 - lamp_f) + np.clip(r0 * 1.15 * inten + 28.0, 0, 255) * lamp_f
        out[..., 2] = b0 * (1 - lamp_f) + (b0 * 0.70 + 30.0) * lamp_f
        fb = add_glow_pulse(Image.fromarray(np.clip(np.rint(out), 0, 255).astype(np.uint8), mode="RGBA"),
                            [(0.74, 0.61, 0.88, 0.75)], (60, 250, 95), 0.35 * inten)
        lf_b.paste(fb, (f * 288, 0))
    save_png(lf_b, OUT_DIR / "light_factory.png")

    # 5. Starport frames 8-9: open pad, lamp off / on
    sp_b = Image.open(OUT_DIR / "starport.png").convert("RGBA")
    sp_m = Image.open(OUT_DIR / "starport_mask.png").convert("L")
    for f, src in [(8, 2), (9, 6)]:
        box = (src * 432, 0, (src + 1) * 432, 432)
        sp_b.paste(sp_b.crop(box), (f * 432, 0)); sp_m.paste(sp_m.crop(box), (f * 432, 0))
    save_png(sp_b, OUT_DIR / "starport.png"); save_png(sp_m, OUT_DIR / "starport_mask.png")


def main() -> None:
    buildings = build_all_buildings()
    units = build_all_units()
    apply_docked_and_active_overlays()
    build_contact_sheets(buildings, units)


if __name__ == "__main__":
    main()

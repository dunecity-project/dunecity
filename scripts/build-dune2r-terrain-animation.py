"""Build Dune2R terrain PNG atlases from a reviewed, edge-locked sprite pack."""

import argparse
import configparser
from io import StringIO
from pathlib import Path

import numpy as np
from PIL import Image, ImageSequence

NAMES = "island up right up_right down up_down down_right not_left left up_left left_right not_down down_left not_right not_up full".split()
SIZE = 192
BORDER = 16


def ambient_frames(base, animation, material):
    with Image.open(animation) as clip:
        timeline = []
        for frame in ImageSequence.Iterator(clip):
            timeline.extend(
                [frame.convert("RGB")]
                * max(1, round(frame.info.get("duration", 83) / 83))
            )
    indices = np.linspace(0, len(timeline) - 1, 12).round().astype(int)
    still = np.asarray(base)
    frames = []
    for phase, index in enumerate(indices):
        pixels = np.array(timeline[index])
        if material == "spice":
            # Bright spice grains catch the light in a traveling band, then settle.
            y, x = np.indices(still.shape[:2])
            grain = np.clip(
                (still[:, :, 0].astype(float) - still[:, :, 1] - 72) / 40, 0, 1
            )
            brightness = np.clip((still[:, :, 0].astype(float) - 162) / 54, 0, 1)
            band = (
                np.maximum(0, np.cos((x + 0.35 * y) / 21 - phase * 2 * np.pi / 11)) ** 5
            )
            fade = np.clip(
                (np.minimum.reduce([x, y, SIZE - 1 - x, SIZE - 1 - y]) - BORDER) / 12,
                0,
                1,
            )
            warmth = grain * brightness * band * fade * np.sin(phase * np.pi / 11) ** 2
            pixels = np.rint(
                np.clip(pixels.astype(float) + warmth[:, :, None] * [25, 19, 6], 0, 255)
            ).astype("uint8")
        frames.append(Image.fromarray(pixels))
    return frames


def disturbed_gravel(base, sand, mask):
    """Temporarily displace loose surface texture where gravel differs from sand."""
    original = np.array(base)
    y, x = np.indices(original.shape[:2])
    on_gravel = (
        np.max(np.abs(original.astype(int) - np.asarray(sand, dtype=int)), axis=2) > 12
    )
    envelope = np.exp(-(((x - 96) / 46) ** 2) - ((y - 96) / 48) ** 2)
    random = np.random.default_rng(773 + mask)
    noise = random.random((SIZE, SIZE))
    # Connected patches keep the perceptible shift localized to individual grains.
    shift = np.asarray(
        Image.fromarray((noise * 255).astype("uint8"))
        .resize((32, 32), Image.Resampling.BOX)
        .resize((SIZE, SIZE), Image.Resampling.BICUBIC)
    )
    weight = np.clip((shift.astype(float) - 121) / 17, 0, 1) * envelope * on_gravel
    weight[:BORDER] = weight[-BORDER:] = 0
    weight[:, :BORDER] = weight[:, -BORDER:] = 0
    moved = np.roll(original, (2, 3), axis=(0, 1)).astype(float)
    frames = []
    for factor in (0, 0.45, 1, 0.78, 0.49, 0.26, 0.10, 0):
        pixels = original + (moved - original) * (weight * factor)[:, :, None]
        frames.append(Image.fromarray(np.rint(pixels).astype("uint8")))
    return frames


def write_atlas(dest, name, frames, base):
    atlas = Image.new("RGB", (4 * SIZE, ((len(frames) + 3) // 4) * SIZE))
    reference = np.asarray(base)
    for i, frame in enumerate(frames):
        if frame.size != (SIZE, SIZE):
            raise ValueError(f"Unexpected tile size in {name}")
        pixels = np.asarray(frame)
        for edge in (
            pixels[:BORDER] == reference[:BORDER],
            pixels[-BORDER:] == reference[-BORDER:],
            pixels[:, :BORDER] == reference[:, :BORDER],
            pixels[:, -BORDER:] == reference[:, -BORDER:],
        ):
            if not edge.all():
                raise ValueError(f"Unstable boundary in {name}, frame {i}")
        atlas.paste(frame, (i % 4 * SIZE, i // 4 * SIZE))
    if not np.array_equal(np.asarray(frames[0]), reference) or not np.array_equal(
        np.asarray(frames[-1]), reference
    ):
        raise ValueError(f"Playback does not join the dormant tile in {name}")
    atlas.save(dest / name, compress_level=8)


def build(pack, reviewed, destination):
    sand = Image.open(pack / "sand/tiles/full.png").convert("RGB")
    for material, terrain_type in (("sand", 1), ("gravel", 2), ("spice", 5)):
        dest = destination / material
        dest.mkdir(parents=True, exist_ok=True)
        cfg = configparser.ConfigParser()
        cfg.optionxform = str
        cfg["Tile"] = dict(
            TerrainType=str(terrain_type), SourceUnit=material, Variants="16"
        )
        cfg["Render"] = dict(PixelsPerTile=str(SIZE))
        for mask, name in enumerate(NAMES):
            tile = "full" if material == "sand" else name
            base = Image.open(pack / material / "tiles" / (tile + ".png")).convert(
                "RGB"
            )
            section = dict(
                Name=name,
                Image=tile + ".png",
                AmbientAtlas=tile + "-wind.png",
                AmbientFrames="12",
                AmbientColumns="4",
                AmbientFrameMs="415",
            )
            if material == "gravel":
                section.update(
                    InteractionAtlas=tile + "-disturbed.png",
                    InteractionFrames="8",
                    InteractionColumns="4",
                    InteractionFrameMs="70",
                )
            cfg["Variant." + str(mask)] = section
            if material == "sand" and mask != 15:
                continue
            base.save(dest / section["Image"])
            write_atlas(
                dest,
                section["AmbientAtlas"],
                ambient_frames(base, reviewed / material / (tile + ".png"), material),
                base,
            )
            if material == "gravel":
                write_atlas(
                    dest,
                    section["InteractionAtlas"],
                    disturbed_gravel(base, sand, mask),
                    base,
                )
        manifest = StringIO()
        cfg.write(manifest, space_around_delimiters=False)
        (dest / "tile.ini").write_text(manifest.getvalue().rstrip() + "\n", encoding="ascii")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("pack", "reviewed", "destination"):
        parser.add_argument(arg, type=Path)
    args = parser.parse_args()
    build(args.pack, args.reviewed, args.destination)

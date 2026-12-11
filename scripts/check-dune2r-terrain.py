"""Exercise the shipped terrain atlas pixels at native and game scale."""

import configparser
from functools import lru_cache
from pathlib import Path
import unittest

from PIL import Image, ImageChops


ROOT = Path(__file__).resolve().parents[1] / "mods/Dune2R/graphics_hd/terrain"
SIZE = 192


@lru_cache(maxsize=None)
def image(path):
    with Image.open(path) as source:
        source.load()
        return source.convert("RGB")


def edges(frame, width):
    w, h = frame.size
    return [
        frame.crop(box).tobytes()
        for box in (
            (0, 0, w, width),
            (w - width, 0, w, h),
            (0, h - width, w, h),
            (0, 0, width, h),
        )
    ]


class TerrainPlaybackAssets(unittest.TestCase):
    def test_every_mask_every_frame_against_dormant_tile(self):
        checked = set()
        static = {}
        for material in ("sand", "gravel", "spice"):
            root = ROOT / material
            manifest = configparser.ConfigParser()
            manifest.read(root / "tile.ini")
            self.assertEqual(manifest.getint("Tile", "Variants"), 16)
            for mask in range(16):
                section = manifest[f"Variant.{mask}"]
                base = image(root / section["Image"])
                self.assertEqual(base.size, (SIZE, SIZE))
                static[material, mask] = edges(base, 1)
                for action in (
                    ("Ambient", "Interaction") if material == "gravel" else ("Ambient",)
                ):
                    target = root / section[action + "Atlas"]
                    if target in checked:
                        continue
                    checked.add(target)
                    columns = section.getint(action + "Columns")
                    count = section.getint(action + "Frames")
                    self.assertGreater(section.getint(action + "FrameMs"), 0)
                    atlas = image(target)
                    self.assertEqual(
                        atlas.size,
                        (columns * SIZE, ((count + columns - 1) // columns) * SIZE),
                    )
                    band = edges(base, 16)
                    small = base.resize((32, 32), Image.Resampling.BOX)
                    changes = []
                    for index in range(count):
                        x, y = (index % columns) * SIZE, (index // columns) * SIZE
                        frame = atlas.crop((x, y, x + SIZE, y + SIZE))
                        self.assertEqual(
                            edges(frame, 16), band, f"{target}, frame {index}"
                        )
                        mini = frame.resize((32, 32), Image.Resampling.BOX)
                        self.assertEqual(edges(mini, 2), edges(small, 2))
                        changes.append(ImageChops.difference(mini, small).getbbox())
                        if index in (0, count - 1):
                            self.assertEqual(frame.tobytes(), base.tobytes())
                    self.assertTrue(any(changes), str(target))
        self.assertEqual(len(checked), 49)
        # Every legal horizontal and vertical join, including gravel beside spice.
        for (material, mask), sides in static.items():
            if material == "sand":
                continue
            for edge, opposite in ((1, 3), (2, 0)):
                for (other, neighbor), neighbor_edges in static.items():
                    connected = bool(mask & (1 << edge))
                    match = (
                        other == material and bool(neighbor & (1 << opposite))
                        if connected
                        else (other == "sand" or not neighbor & (1 << opposite))
                    )
                    if match:
                        self.assertEqual(sides[edge], neighbor_edges[opposite])


if __name__ == "__main__":
    unittest.main()

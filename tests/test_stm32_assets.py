"""Checks for the STM32 RGB565 preview asset converter."""

import re
import struct
import sys
import tempfile
import unittest
from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

import stm32_assets  # noqa: E402


def planar4(pixels):
    """Encode 64 palette indices as one SNES four-bit planar tile."""
    payload = bytearray(32)
    for row in range(8):
        for column in range(8):
            value = pixels[row * 8 + column]
            for plane in range(4):
                offset = (plane // 2) * 16 + row * 2 + plane % 2
                payload[offset] |= ((value >> plane) & 1) << (7 - column)
    return bytes(payload)


def write_inputs(folder):
    image = Image.new("RGB", (512, 224))
    background = []
    for y in range(224):
        for x in range(512):
            colour = (x * 3 % 200, y * 3 % 200, (x + y) % 200)
            background.append(colour)
    image.putdata(background)
    image.save(folder / "room-preview.png")

    tile = [0] * 64
    tile[1] = 5
    tile[10] = 15
    patterns = planar4(tile) + bytes(32) * (16 * 30 - 1)
    (folder / "actors.pic").write_bytes(patterns)
    palette0 = [0] + [i * 100 for i in range(1, 16)]
    palette1 = [0] + [i * 50 for i in range(1, 16)]
    (folder / "actors.pal").write_bytes(
        struct.pack("<16H", *palette0) + struct.pack("<16H", *palette1))
    return background, tile, palette0, palette1


class Stm32AssetsTest(unittest.TestCase):
    def test_generator_packs_scene_and_actor_palettes(self):
        with tempfile.TemporaryDirectory() as temporary:
            folder = Path(temporary)
            generated = folder / "generated"
            output = folder / "out"
            generated.mkdir()
            background, tile, palette0, palette1 = write_inputs(generated)
            report = stm32_assets.compile_stm32_assets(generated, output)
            self.assertEqual(report["scene_pixels"], 512 * 224)
            self.assertEqual(report["actor_pixels"], 128 * 240)
            source = (output / "stm32_preview_assets.c").read_text()
            header = (output / "stm32_preview_assets.h").read_text()
            self.assertIn("DECEPTUS_STM32_PREVIEW_VIEW_WIDTH 256", header)
            arrays = re.findall(r"static const DeceptusU16 stm32_preview_(\w+)\[\d+\] = \{(.*?)\};",
                                source, re.S)
            tables = {name: [int(value, 16) for value in re.findall(r"0x([0-9A-F]{4})", body)]
                      for name, body in arrays}
            first = background[0]
            expected = ((first[0] >> 3) << 11) | ((first[1] >> 2) << 5) | (first[2] >> 3)
            self.assertEqual(tables["background"][0], expected)
            self.assertEqual(len(tables["background"]), 512 * 224)
            # Tile 0 has index 5 at sheet pixel 1 and index 15 at sheet pixel 130.
            for name, palette in (("actors_0", palette0), ("actors_1", palette1)):
                self.assertEqual(tables[name][0], stm32_assets.TRANSPARENT)
                self.assertEqual(tables[name][1], stm32_assets.rgb555_to_565(palette[5]))
                self.assertEqual(tables[name][130], stm32_assets.rgb555_to_565(palette[15]))
            self.assertEqual(tables["actors_0"][8], stm32_assets.TRANSPARENT)
            self.assertEqual(report["sha256"], stm32_assets.compile_stm32_assets(generated, output)["sha256"])


if __name__ == "__main__":
    unittest.main()

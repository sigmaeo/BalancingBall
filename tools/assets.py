"""Rebuild the RGB565 artwork and raster glyphs used by the firmware."""

import argparse
from pathlib import Path
import random
import struct

import numpy as np
from PIL import Image, ImageDraw, ImageFont

ASSETS = Path(__file__).resolve().parents[1] / "assets"
SIZE = 466
CHARS = "".join(map(chr, range(32, 127))) + "äöüÄÖÜß"


def rgb565(image, path):
    a = np.asarray(image.convert("RGB"), dtype=np.uint16)
    bits = ((a[:, :, 0] >> 3) << 11) | ((a[:, :, 1] >> 2) << 5) | (a[:, :, 2] >> 3)
    bits.astype(">u2").tofile(path)


def meadow():
    rng = np.random.default_rng(815)
    y, x = np.indices((SIZE, SIZE))

    def noise(resolution):
        coarse = rng.integers(0, 256, (resolution, resolution), dtype=np.uint8)
        return np.asarray(Image.fromarray(coarse).resize((SIZE, SIZE), Image.Resampling.BICUBIC)) / 255 - 0.5

    perimeter = np.minimum(1, np.hypot((x - 223) / 244, (y - 232) / 253))
    darkening = 19 * perimeter**2 + 11 * perimeter**7
    grass = 63 * noise(7) + 32 * noise(21) + 18 * noise(78) + 16 * noise(SIZE)
    grass += 2.7 * np.sin(y * .085 + .6 * np.sin(x * .012))
    sun = np.clip(1 - np.hypot((x - 120) / 340, (y - 132) / 370), 0, 1)
    base = np.stack((47 + grass * .76 + sun * 19 - .85 * darkening,
                     107 + grass + sun * 19 - darkening,
                     33 + grass * .51 + sun * 3 - .52 * darkening), axis=-1)
    image = Image.fromarray(np.clip(base, 0, 255).astype(np.uint8))
    draw = ImageDraw.Draw(image, "RGBA")
    scatter = random.Random(901)
    palette = [(143, 180, 51, 62), (157, 167, 66, 75), (31, 74, 20, 86),
               (188, 192, 81, 60), (25, 82, 36, 104), (97, 151, 41, 90)]
    for _ in range(22800):
        xx, yy = [scatter.randrange(SIZE) for _ in range(2)]
        spread = scatter.randint(1, 4)
        draw.line((xx, yy, xx + scatter.randint(-2, 2), yy - spread), scatter.choice(palette))
    return image


def fonts(regular, bold):
    contents = bytearray()
    pixels = bytearray()
    for size, face in ((17, regular), (24, bold), (42, bold)):
        font = ImageFont.truetype(str(face), size)
        for letter in CHARS:
            left, top, right, bottom = font.getbbox(letter, anchor="lt")
            # Keep each glyph on the same baseline, including accents and descenders.
            _, offset_y, _, _ = font.getbbox(letter)
            mask = Image.new("L", (right - left, bottom - top))
            if mask.width and mask.height:
                ImageDraw.Draw(mask).text((-left, 0), letter, font=font, fill=255, anchor="lt")
            contents.extend(struct.pack("<I4B", len(pixels), mask.width, mask.height,
                                        offset_y, round(font.getlength(letter))))
            pixels.extend(mask.tobytes())
    (ASSETS / "font.bin").write_bytes(contents + pixels)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--regular", type=Path, default=ASSETS / "NotoSans-Regular.ttf")
    parser.add_argument("--bold", type=Path, default=ASSETS / "NotoSans-Bold.ttf")
    args = parser.parse_args()
    rgb565(Image.open(ASSETS / "startbild.png"), ASSETS / "splash.rgb")
    rgb565(meadow(), ASSETS / "meadow.rgb")
    fonts(args.regular, args.bold)

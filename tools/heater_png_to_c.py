"""Generate LVGL RGB565 plus alpha artwork from heater PNGs."""

import argparse
from pathlib import Path
from struct import iter_unpack

from PIL import Image


def convert(path, byte_order):
    symbol = f"ui_img_{path.stem}_png"
    with Image.open(path) as original:
        image = original.convert("RGBA")
        width, height = image.size
        pixels = bytearray()
        for red, green, blue, alpha in iter_unpack("4B", image.tobytes()):
            rgb565 = ((red >> 3) << 11) | ((green >> 2) << 5) | (blue >> 3)
            pixels.extend(rgb565.to_bytes(2, byte_order))
            pixels.append(alpha)
    rows = (", ".join(f"0x{value:02x}" for value in pixels[offset:offset + 24])
            for offset in range(0, len(pixels), 24))
    bitmap = ",\n    ".join(rows)
    return f"""
static const uint8_t {symbol}_data[] = {{
    {bitmap}
}};

const lv_img_dsc_t {symbol} = {{
    .header.cf = LV_IMG_CF_TRUE_COLOR_ALPHA,
    .header.w = {width},
    .header.h = {height},
    .data_size = sizeof({symbol}_data),
    .data = {symbol}_data,
}};
"""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("byte_order", choices=("little", "big"))
    parser.add_argument("output", type=Path)
    parser.add_argument("inputs", nargs="+", type=Path)
    args = parser.parse_args()
    sources = ['#include "lvgl.h"\n']
    sources.extend(convert(path, args.byte_order) for path in args.inputs)
    args.output.write_text("\n".join(sources), encoding="ascii")


if __name__ == "__main__":
    main()
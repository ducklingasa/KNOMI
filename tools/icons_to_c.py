"""Convert transparent telemetry PNGs into LVGL alpha-only images."""

import sys
from pathlib import Path

from PIL import Image


def main(output, *icons):
    sources = ['#include "lvgl.h"\n']
    for path in map(Path, icons):
        symbol = f"knomi_{path.stem}_icon"
        with Image.open(path) as image:
            width, height = image.size
            pixels = image.getchannel("A").tobytes()
        rows = [", ".join(f"0x{pixel:02x}" for pixel in pixels[offset:offset + width])
                for offset in range(0, len(pixels), width)]
        bitmap = ",\n    ".join(rows)
        sources.append(f"""
static const uint8_t {symbol}_data[] = {{
    {bitmap}
}};

const lv_img_dsc_t {symbol} = {{
    .header.cf = LV_IMG_CF_ALPHA_8BIT,
    .header.w = {width},
    .header.h = {height},
    .data_size = sizeof({symbol}_data),
    .data = {symbol}_data,
}};
""")
    Path(output).write_text("\n".join(sources), encoding="ascii")


if __name__ == "__main__":
    main(*sys.argv[1:])
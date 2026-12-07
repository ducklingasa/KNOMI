"""Regenerate the Input shaping artwork from the first green probing frame."""

import math
from shutil import copyfile
from pathlib import Path
from tempfile import TemporaryDirectory

from PIL import Image, ImageSequence

def main():
    assets = Path(__file__).resolve().parents[1] / "src/ui/assets/gif"
    with Image.open(assets / "probing_green.gif") as original:
        first = original.convert("RGB")

    head_region = (0, 0, first.width, 90)
    head = first.crop(head_region)
    head_bounds = head.getbbox()
    if first.size != (155, 123) or head_bounds is None or head_bounds[3] >= head.height:
        raise ValueError("Unexpected probing artwork layout")
    palette = first.quantize()
    palette.info.clear()
    head = palette.crop(head_bounds)
    bed = palette.copy()
    bed.paste(palette.getpixel((0, 0)), head_region)

    frames = []
    frame_count = 30
    for frame_index in range(frame_count):
        frame = bed.copy()
        offset = round(29 * math.sin(math.tau * frame_index / frame_count))
        frame.paste(head, (head_bounds[0] + offset, head_bounds[1]))
        frames.append(frame)

    with TemporaryDirectory() as directory:
        gif = Path(directory) / "input_shaping.gif"
        frames[0].save(gif, save_all=True, append_images=frames[1:], duration=40, loop=0, disposal=1,
                   optimize=False)
        with Image.open(gif) as animation:
            playback = [frame.convert("RGB").tobytes()
                        for frame in ImageSequence.Iterator(animation)
                        for _ in range(frame.info["duration"] // 40)]
        if (playback != [frame.convert("RGB").tobytes() for frame in frames]
                or playback[0] != first.tobytes()):
            raise ValueError("Encoded Input shaping animation does not match the source frames")
        copyfile(gif, assets / "input_shaping_green.gif")


if __name__ == "__main__":
    main()
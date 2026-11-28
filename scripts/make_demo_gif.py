"""Turns the frames of scripts\\record_demo.ps1 into the README's demo GIF.

    python scripts\\make_demo_gif.py <frames folder> <out.gif> [--scale 0.75]

Identical frames in a row become one longer frame, the last one is held a
moment before the loop starts again, and every frame shares one palette
(a UI has few colours) so the file stays small. Needs Pillow.
"""
import argparse
import glob
import os

from PIL import Image, ImageChops

FRAME_MS = 100
LAST_FRAME_MS = 2500


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("frames")
    parser.add_argument("out")
    parser.add_argument("--scale", type=float, default=0.75)
    # Pixels cut off left, top, right, bottom: the window's rounded corners.
    parser.add_argument("--trim", default="8,0,4,14")
    args = parser.parse_args()
    trim = [int(x) for x in args.trim.split(",")]

    paths = sorted(glob.glob(os.path.join(args.frames, "frame-*.png")))
    if not paths:
        raise SystemExit("no frames in " + args.frames)

    frames, durations = [], []
    for path in paths:
        image = Image.open(path).convert("RGB")
        image = image.crop((trim[0], trim[1], image.width - trim[2], image.height - trim[3]))
        if args.scale != 1.0:
            size = (round(image.width * args.scale), round(image.height * args.scale))
            image = image.resize(size, Image.LANCZOS)
        if frames and ImageChops.difference(image, frames[-1]).getbbox() is None:
            durations[-1] += FRAME_MS
            continue
        frames.append(image)
        durations.append(FRAME_MS)
    durations[-1] = max(durations[-1], LAST_FRAME_MS)

    # One palette from a strip of all frames, applied to each.
    strip = Image.new("RGB", (frames[0].width, frames[0].height * min(len(frames), 8)))
    step = max(1, len(frames) // 8)
    for i, frame in enumerate(frames[::step][:8]):
        strip.paste(frame, (0, i * frames[0].height))
    palette = strip.quantize(colors=128, method=Image.MEDIANCUT)
    quantized = [frame.quantize(palette=palette, dither=Image.Dither.NONE) for frame in frames]

    quantized[0].save(args.out, save_all=True, append_images=quantized[1:], duration=durations,
                      loop=0, optimize=True, disposal=1)
    print(f"{args.out}: {len(frames)} frames, {sum(durations) / 1000:.1f} s, "
          f"{os.path.getsize(args.out) / 1024:.0f} KB")


if __name__ == "__main__":
    main()

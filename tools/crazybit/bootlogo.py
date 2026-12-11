"""Draw the mono theme's boot logo: the WPS meter as a burst of 1-bit bars,
mirrored into a dithered reflection, on a 4x pixel grid.

    bootlogo.py <width> <height> <out.jpeg>
"""
import math
import sys

from PIL import Image

SCALE = 4
BARS = 31  # odd, so one bar stands in the middle
BAR_W, GAP = 2, 1


def main(width, height, out):
    w, h = width // SCALE, height // SCALE
    img = Image.new("1", (w, h), 0)
    px = img.load()
    mid = h // 2
    pitch = BAR_W + GAP
    left = (w - (BARS * pitch - GAP)) // 2
    tallest = int(h * 0.22)
    for i in range(BARS):
        # A bell, rippled, the same on both sides of the middle.
        d = abs(i - BARS // 2) / (BARS // 2)
        env = math.exp(-3.2 * d * d)
        ripple = 0.55 + 0.45 * abs(math.cos(d * 9.0))
        bar = max(2, int(tallest * env * ripple))
        x0 = left + i * pitch
        for x in range(x0, x0 + BAR_W):
            for y in range(mid - bar, mid):
                px[x, y] = 1
            # The reflection: half as tall, a checkerboard.
            for y in range(mid + 1, mid + 1 + bar // 2):
                if (x + y) % 2 == 0:
                    px[x, y] = 1
    # The line the bars stand on, dotted like the WPS's progress.
    for x in range(left - 6, left + BARS * pitch + 5):
        if x % 2 == 0:
            px[x, mid] = 1
    big = img.resize((w * SCALE, h * SCALE), Image.NEAREST).convert("RGB")
    canvas = Image.new("RGB", (width, height), "black")
    canvas.paste(big, ((width - big.width) // 2, (height - big.height) // 2))
    # Full-resolution colour and the highest quality: hard black and white
    # edges are what JPEG blurs first.
    canvas.save(out, "JPEG", quality=95, subsampling=0, optimize=True)


if __name__ == "__main__":
    main(int(sys.argv[1]), int(sys.argv[2]), sys.argv[3])

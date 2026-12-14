"""Rebuild the original logo PNG and animated GIF. Requires Pillow."""

import math
from pathlib import Path

from PIL import Image, ImageChops, ImageDraw, ImageFilter


SIZE = 384
GRID = 128
ASSETS = Path(__file__).resolve().parents[1] / "assets"


def points(path):
    """Sample cubic Bézier outlines at the asset's drawing scale."""
    cursor = path[0]
    outline = [cursor]
    for a, b, end in path[1:]:
        for i in range(1, 21):
            t = i / 20
            u = 1 - t
            outline.append(tuple(
                u ** 3 * cursor[j] + 3 * u ** 2 * t * a[j] +
                3 * u * t ** 2 * b[j] + t ** 3 * end[j] for j in range(2)
            ))
        cursor = end
    return outline


def flame_mask(path):
    mask = Image.new("L", (SIZE, SIZE))
    ImageDraw.Draw(mask).polygon([(x * 3, y * 3) for x, y in points(path)], fill=255)
    return mask


def blend(a, b, fraction):
    return tuple(round(x + (y - x) * fraction) for x, y in zip(a, b))


def gradient(stops):
    layer = Image.new("RGBA", (SIZE, SIZE))
    draw = ImageDraw.Draw(layer)
    for y in range(SIZE):
        value = y / (SIZE - 1)
        for left, right in zip(stops, stops[1:]):
            if left[0] <= value <= right[0]:
                color = blend(left[1], right[1], (value - left[0]) / (right[0] - left[0]))
                draw.line((0, y, SIZE, y), fill=color)
                break
    return layer


def paint(layer, fill, mask):
    fill = fill.copy()
    fill.putalpha(ImageChops.multiply(fill.getchannel("A"), mask))
    layer.alpha_composite(fill)


def pixels(box):
    return tuple(round(x * SIZE / GRID) for x in box)


def logo(phase, tile_background=True):
    heat = math.sin(phase)
    icon = Image.new("RGBA", (SIZE, SIZE))
    if tile_background:
        tile = Image.new("L", (SIZE, SIZE))
        ImageDraw.Draw(tile).rounded_rectangle(pixels((5, 5, 123, 123)), radius=81, fill=255)
        paint(icon, gradient([(0, (48, 30, 43, 255)), (1, (20, 13, 25, 255))]), tile)
        draw = ImageDraw.Draw(icon)
        draw.rounded_rectangle(pixels((5.5, 5.5, 122.5, 122.5)), radius=79,
                               outline=(100, 61, 71, 255), width=3)
        draw.rounded_rectangle(pixels((14, 14, 114, 114)), radius=54,
                               outline=(67, 45, 59, 255), width=2)

    outer = flame_mask([
        (35, 91),
        ((21, 78), (35, 57), (49, 45)),
        ((59, 36), (59, 27), (60 + heat * 3, 18 - heat * 2)),
        ((76, 25), (83, 39), (81, 52)),
        ((89, 49), (92, 40), (91, 34)),
        ((106, 49), (108, 72), (99, 87)),
        ((92, 99), (80, 105), (67, 105)),
        ((54, 105), (45, 102), (35, 91)),
    ])
    glow = outer.filter(ImageFilter.GaussianBlur(24 + heat * 3))
    glow = glow.point(lambda alpha: round(alpha * 0.39))
    paint(icon, Image.new("RGBA", icon.size, (255, 91, 33, 255)), glow)
    paint(icon, gradient([(0, (255, 206, 132, 255)), (0.50, (255, 126, 48, 255)),
                          (1, (232, 44, 58, 255))]), outer)

    inside = flame_mask([
        (61, 99),
        ((45, 95), (46, 81), (57, 68)),
        ((66, 58), (69, 53), (68 + heat * 2, 46)),
        ((82, 52), (88, 63), (84, 74)),
        ((90, 72), (93, 66), (94, 60)),
        ((97, 75), (91, 92), (79, 98)),
        ((73, 101), (67, 101), (61, 99)),
    ])
    paint(icon, gradient([(0, (255, 240, 197, 255)), (0.56, (255, 214, 138, 255)),
                          (1, (255, 139, 66, 255))]), inside)
    draw = ImageDraw.Draw(icon)
    draw.line(pixels((46, 104, 35, 111, 58, 109)), fill=(250, 96, 59, 255), width=7)
    for x, y, radius, shift in [(29, 51, 2, 0), (89, 23, 1.65, 1), (102, 93, 1.55, 2)]:
        y += 2.6 * math.sin(phase + shift)
        color = blend((133, 57, 52, 255), (255, 168, 98, 255),
                      0.58 + 0.32 * math.sin(phase + shift))
        draw.ellipse(pixels((x - radius, y - radius, x + radius, y + radius)), fill=color)
    return icon


def main():
    ASSETS.mkdir(exist_ok=True)
    static = logo(0).resize((256, 256), Image.Resampling.LANCZOS)
    static.save(ASSETS / "logo.png")
    static.save(ASSETS / "logo.ico", sizes=[(size, size) for size in (16, 32, 48, 64, 128, 256)])
    logo(0, tile_background=False).resize((256, 256), Image.Resampling.LANCZOS).save(ASSETS / "logo-flame.png")
    frames = []
    for index in range(24):
        frame = logo(math.tau * index / 24, tile_background=False).resize((256, 256), Image.Resampling.LANCZOS)
        # GIF has a single transparent index. Keep the soft glow in the PNG and
        # use the same clean silhouette in each frame of the animation.
        transparent = frame.getchannel("A").point(lambda value: 255 if value < 128 else 0)
        indexed = frame.convert("RGB").quantize(colors=255, dither=Image.Dither.NONE)
        indexed.paste(255, mask=transparent)
        frames.append(indexed)
    frames[0].save(ASSETS / "logo-animated.gif", save_all=True,
                   append_images=frames[1:], duration=80, loop=0, disposal=2,
                   transparency=255, background=255, optimize=False)


if __name__ == "__main__":
    main()

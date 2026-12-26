# SPDX-License-Identifier: GPL-3.0-or-later
"""Draws the app and tray icons from the geometry of assets/logo.png (python tools/make_icons.py).

The logo has a thin ring that disappears under 96 px. The small sizes keep the aperture and the red dot only,
larger in their tile. The tray has two states: the red dot is there when the mod answers, absent when it does not.
"""
from __future__ import annotations

import math
from pathlib import Path

from PIL import Image, ImageDraw

OUT = Path(__file__).resolve().parent.parent / "app" / "icons"
INK, TILE, RED, RING = (232, 233, 238, 255), (23, 24, 28, 255), (195, 66, 45, 255), (52, 58, 68, 255)
SS = 8  # supersampling


def aperture(draw: ImageDraw.ImageDraw, c: float, radius: float, gap: float, ink, ground) -> None:
    """White disc cut by six lines that turn around a hexagon, as in the logo (hexagon apothem = 48/141 of the radius)."""
    draw.ellipse([c - radius, c - radius, c + radius, c + radius], fill=ink)
    apothem = radius * 48 / 141
    side = apothem / math.cos(math.pi / 6)
    corners = [(c + side * math.cos(math.radians(150 + 60 * k)), c + side * math.sin(math.radians(150 + 60 * k))) for k in range(6)]
    draw.polygon(corners, fill=ground)
    for k in range(6):
        x, y = corners[k]
        # Each cut starts at a corner, follows the side of the hexagon and leaves the disc.
        nx, ny = corners[(k + 1) % 6]
        length = math.hypot(nx - x, ny - y)
        far = radius * 1.6
        ex, ey = x + (nx - x) / length * far, y + (ny - y) / length * far
        draw.line([(x, y), (ex, ey)], fill=ground, width=max(1, round(gap)))


def icon(size: int, dot: bool = True, tile: bool = True) -> Image.Image:
    n = size * SS
    image = Image.new("RGBA", (n, n), (0, 0, 0, 0))
    draw = ImageDraw.Draw(image)
    if tile:
        draw.rounded_rectangle([0, 0, n - 1, n - 1], radius=n * 0.16, fill=TILE)
    small = size < 96
    c = n / 2
    radius = n * (0.40 if small else 0.275)
    aperture(draw, c, radius, n * (0.05 if small else 0.021), INK, TILE)
    if not small:  # after the aperture: its cuts run past the disc
        ring = n * 0.375
        draw.ellipse([c - ring, c - ring, c + ring, c + ring], outline=RING, width=max(1, round(n * 0.009)))
    if dot:
        r = n * (0.14 if small else 0.032)
        x, y = (n * 0.82, n * 0.18) if small else (n * 391 / 512, n * 121 / 512)
        if small:  # a gap of the tile colour keeps the dot apart from the blades
            g = r + n * 0.055
            draw.ellipse([x - g, y - g, x + g, y + g], fill=TILE)
        draw.ellipse([x - r, y - r, x + r, y + r], fill=RED)
    return image.resize((size, size), Image.LANCZOS)


def main() -> None:
    OUT.mkdir(parents=True, exist_ok=True)
    sizes = [16, 20, 24, 32, 40, 48, 64, 128, 256]
    images = {s: icon(s) for s in sizes}
    images[256].save(OUT / "icon.ico", sizes=[(s, s) for s in sizes], append_images=[images[s] for s in sizes if s != 256])
    for s in (32, 128, 256, 512):
        icon(s).save(OUT / f"{s}x{s}.png")
    icon(1024).save(OUT / "icon.icns")
    icon(32).save(OUT / "tray_on.png")
    icon(32, dot=False).save(OUT / "tray_off.png")


if __name__ == "__main__":
    main()

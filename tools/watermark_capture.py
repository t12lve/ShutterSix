# SPDX-License-Identifier: GPL-3.0-or-later
"""Apply the official ShutterSix bottom-left watermark (assets/logo.png + Bebas Neue 'SHUTTERSIX').

Usage:
    python tools/watermark_capture.py <input_image> <output_image> [--max-width 1600] [--quality 90]
"""

from __future__ import annotations

import argparse
from pathlib import Path
from PIL import Image, ImageDraw, ImageFilter, ImageFont

REPO_ROOT = Path(__file__).resolve().parent.parent
DEFAULT_LOGO = REPO_ROOT / "assets" / "logo.png"
DEFAULT_FONT = REPO_ROOT / "assets" / "fonts" / "BebasNeue-Regular.ttf"


def apply_shuttersix_watermark(
    src_path: str | Path,
    dst_path: str | Path,
    *,
    max_width: int = 1600,
    quality: int = 90,
    logo_path: Path = DEFAULT_LOGO,
    font_path: Path = DEFAULT_FONT,
    label: str = "SHUTTERSIX",
    position: str = "bottom-left",
) -> Path:
    src = Path(src_path)
    dst = Path(dst_path)
    dst.parent.mkdir(parents=True, exist_ok=True)

    im = Image.open(src).convert("RGBA")
    if max_width > 0 and im.width > max_width:
        scale = max_width / float(im.width)
        im = im.resize((max_width, max(1, round(im.height * scale))), Image.Resampling.LANCZOS)

    w, h = im.size
    # Match docs/media/shot-jason.jpg (1600x900 -> 62px flush bottom-left logo, 22px cap-height Bebas Neue).
    logo_size = max(28, round(min(w, h) * 0.0689))
    logo = Image.open(logo_path).convert("RGBA").resize((logo_size, logo_size), Image.Resampling.LANCZOS)

    if position == "top-center":
        logo_x = round(w * 0.42)
        logo_y = round(logo_size * 0.18)
    else:
        logo_x = 0
        logo_y = 0 if position == "top-left" else (h - logo_size)
    im.alpha_composite(logo, (logo_x, logo_y))

    # Measure Bebas Neue size so cap height matches ~0.355 * logo_size (22px at 62px logo).
    target_cap_h = max(12.0, logo_size * 0.355)
    font_px = max(14, round(target_cap_h * 1.40))
    font = ImageFont.truetype(str(font_path), font_px)
    sample_bbox = font.getbbox("SHUTTERSIX")
    actual_cap_h = max(1, sample_bbox[3] - sample_bbox[1])
    if abs(actual_cap_h - target_cap_h) > 1.0:
        font_px = max(12, round(font_px * (target_cap_h / actual_cap_h)))
        font = ImageFont.truetype(str(font_path), font_px)

    tracking = max(2.0, logo_size * 0.095)
    gap = round(logo_size * 0.21)

    # Render crisp tracked text + subtle drop shadow onto an alpha overlay.
    overlay = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    shadow_layer = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    sdraw = ImageDraw.Draw(shadow_layer)
    tdraw = ImageDraw.Draw(overlay)

    ref_bbox = font.getbbox(label)
    glyph_top = ref_bbox[1]
    glyph_h = ref_bbox[3] - ref_bbox[1]
    text_y = round(logo_y + (logo_size - glyph_h) * 0.5 - glyph_top)
    cx = float(logo_x + logo_size + gap)

    shadow_off = max(1, round(logo_size * 0.025))
    for ch in label:
        sdraw.text((round(cx), text_y + shadow_off), ch, font=font, fill=(0, 0, 0, 150))
        tdraw.text((round(cx), text_y), ch, font=font, fill=(255, 255, 255, 245))
        adv = font.getlength(ch)
        cx += adv + tracking

    shadow_layer = shadow_layer.filter(ImageFilter.GaussianBlur(radius=max(1.0, logo_size * 0.03)))
    im = Image.alpha_composite(im, shadow_layer)
    im = Image.alpha_composite(im, overlay)

    if dst.suffix.lower() in (".jpg", ".jpeg"):
        im.convert("RGB").save(dst, format="JPEG", quality=quality, subsampling=0, optimize=True)
    else:
        im.save(dst)
    return dst


def main() -> None:
    parser = argparse.ArgumentParser(description="Apply the official ShutterSix Bebas Neue watermark.")
    parser.add_argument("input", help="Source image path (PNG/JPG)")
    parser.add_argument("output", help="Destination image path (JPG/PNG)")
    parser.add_argument("--max-width", type=int, default=1600, help="Max output width in pixels (0 = keep original)")
    parser.add_argument("--quality", type=int, default=90, help="JPEG quality (default: 90)")
    parser.add_argument("--position", choices=["bottom-left", "top-left", "top-center"], default="bottom-left", help="Corner placement")
    args = parser.parse_args()
    out = apply_shuttersix_watermark(
        args.input,
        args.output,
        max_width=args.max_width,
        quality=args.quality,
        position=args.position,
    )
    print(f"Watermarked -> {out} ({out.stat().st_size} bytes)")


if __name__ == "__main__":
    main()

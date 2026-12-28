#!/usr/bin/env python3
"""Trim, center, and downscale Cat Cursor's 26 transparent 2K PNG sprites into src/sprites/."""

from __future__ import annotations

from pathlib import Path
from PIL import Image
import numpy as np

SRC_ROOT = Path("/home/synapse/Documents/Cat_Cursor_Sprites")
DST_ROOT = Path(__file__).resolve().parent.parent / "src" / "sprites"

# (src_rel, dst_name, mode, size)
# mode:
#   "w"    -> trim alpha bbox (+4px pad), scale so width <= size
#   "max"  -> trim alpha bbox (+4px pad), scale so max(w, h) <= size
#   "sq"   -> trim alpha bbox (+4px pad), center inside square transparent canvas, scale to size x size
SPECS = [
    # pond_and_koi (8)
    ("pond_and_koi/output/01_koi_pond_basin.png", "pond_basin.png", "w", 640),
    ("pond_and_koi/output/02_koi_pond_water_surface.png", "pond_surface.png", "w", 512),
    ("pond_and_koi/output/03_koi_fish_kohaku.png", "koi_kohaku.png", "w", 192),
    ("pond_and_koi/output/04_koi_fish_yamabuki.png", "koi_yamabuki.png", "w", 192),
    ("pond_and_koi/output/05_koi_fish_showa.png", "koi_showa.png", "w", 192),
    ("pond_and_koi/output/06_koi_fish_asagi.png", "koi_asagi.png", "w", 192),
    ("pond_and_koi/output/07_water_splash_burst.png", "water_splash.png", "max", 192),
    ("pond_and_koi/output/08_water_ripple_ring.png", "water_ripple.png", "w", 256),
    # toys_and_snacks (6)
    ("toys_and_snacks/output/01_ball_pink_yarn.png", "ball_yarn.png", "sq", 160),
    ("toys_and_snacks/output/02_ball_tennis.png", "ball_tennis.png", "sq", 160),
    ("toys_and_snacks/output/03_ball_jingle_bell.png", "ball_jingle.png", "sq", 160),
    ("toys_and_snacks/output/04_movie_popcorn_bucket.png", "movie_popcorn.png", "max", 220),
    ("toys_and_snacks/output/05_mini_keyboard_solo.png", "mini_keyboard.png", "w", 240),
    ("toys_and_snacks/output/06_puff_cloud_effect.png", "puff_cloud.png", "sq", 220),
    # stalk_props (6)
    ("stalk_props/output/01_prop_potted_bush_tree.png", "prop_bush_tree.png", "max", 256),
    ("stalk_props/output/02_prop_oak_cupboard.png", "prop_cupboard.png", "max", 256),
    ("stalk_props/output/03_prop_retro_crt_tv.png", "prop_retro_tv.png", "max", 256),
    ("stalk_props/output/04_prop_stealth_cardboard_box.png", "prop_cardboard_box.png", "max", 256),
    ("stalk_props/output/05_prop_tactical_aim_reticle.png", "prop_aim_reticle.png", "sq", 220),
    ("stalk_props/output/06_prop_ceramic_cactus_pot.png", "prop_cactus_pot.png", "max", 256),
    # studio_desk (6)
    ("studio_desk/output/01_desk_pc_tower.png", "desk_pc_tower.png", "max", 256),
    ("studio_desk/output/02_desk_studio_monitor_back.png", "desk_monitor_back.png", "max", 256),
    ("studio_desk/output/03_desk_mech_keyboard.png", "desk_mech_keyboard.png", "w", 280),
    ("studio_desk/output/04_desk_wireless_mouse.png", "desk_wireless_mouse.png", "max", 160),
    ("studio_desk/output/05_desk_coffee_mug.png", "desk_coffee_mug.png", "max", 160),
    ("studio_desk/output/06_desk_mini_succulent.png", "desk_mini_succulent.png", "max", 160),
]


def trim_rgba(im: Image.Image, thresh: int = 24, min_px: int = 3, pad: int = 6) -> Image.Image:
    arr = np.asarray(im)
    alpha = arr[:, :, 3]
    rows = np.where((alpha > thresh).sum(axis=1) >= min_px)[0]
    cols = np.where((alpha > thresh).sum(axis=0) >= min_px)[0]
    if len(rows) == 0 or len(cols) == 0:
        raise ValueError("Source image has no visible pixels above alpha threshold!")
    x0 = max(0, int(cols[0]) - pad)
    y0 = max(0, int(rows[0]) - pad)
    x1 = min(im.width, int(cols[-1]) + 1 + pad)
    y1 = min(im.height, int(rows[-1]) + 1 + pad)
    return im.crop((x0, y0, x1, y1))


def main() -> None:
    DST_ROOT.mkdir(parents=True, exist_ok=True)
    total_bytes = 0
    for src_rel, dst_name, mode, size in SPECS:
        src = SRC_ROOT / src_rel
        if not src.is_file():
            raise FileNotFoundError(f"Missing sprite source: {src}")
        im = Image.open(src).convert("RGBA")
        cropped = trim_rgba(im, thresh=24, min_px=3, pad=6)
        if mode == "sq":
            side = max(cropped.width, cropped.height)
            canvas = Image.new("RGBA", (side, side), (0, 0, 0, 0))
            canvas.paste(cropped, ((side - cropped.width) // 2, (side - cropped.height) // 2))
            out = canvas.resize((size, size), Image.Resampling.LANCZOS)
        elif mode == "w":
            if cropped.width > size:
                scale = size / cropped.width
                out = cropped.resize(
                    (size, max(1, round(cropped.height * scale))), Image.Resampling.LANCZOS
                )
            else:
                out = cropped
        elif mode == "max":
            m = max(cropped.width, cropped.height)
            if m > size:
                scale = size / m
                out = cropped.resize(
                    (max(1, round(cropped.width * scale)), max(1, round(cropped.height * scale))),
                    Image.Resampling.LANCZOS,
                )
            else:
                out = cropped
        else:
            raise ValueError(f"Unknown mode: {mode}")

        dst = DST_ROOT / dst_name
        out.save(dst, format="PNG", optimize=True)
        sz = dst.stat().st_size
        total_bytes += sz
        print(f"{dst_name:24s} {out.width:3d}x{out.height:<3d}  {sz / 1024:6.1f} KB")
    print(f"Packed {len(SPECS)} sprites ({total_bytes / (1024 * 1024):.2f} MB total) -> {DST_ROOT}")


if __name__ == "__main__":
    main()

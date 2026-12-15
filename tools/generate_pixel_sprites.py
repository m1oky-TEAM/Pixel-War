#!/usr/bin/env python3
"""Generates fine-grained crisp 24x24 pixel-art unit, building & map icons for Pixel-War."""

from pathlib import Path
from PIL import Image, ImageDraw

OUT = Path("assets/sprites")


def new_icon(size: int = 24) -> tuple[Image.Image, ImageDraw.ImageDraw]:
    img = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    return img, ImageDraw.Draw(img)


def save_icon(name: str, img: Image.Image) -> None:
    OUT.mkdir(parents=True, exist_ok=True)
    img.save(OUT / f"{name}.png")


def main() -> None:
    OUT.mkdir(parents=True, exist_ok=True)
    fg = (232, 240, 250, 255)
    hi = (255, 255, 255, 255)
    mid = (152, 174, 198, 255)
    dark = (22, 28, 38, 255)
    accent = (245, 192, 68, 255)

    # 1. Infantry (helmet + rifle silhouette)
    im, d = new_icon()
    d.ellipse([9, 3, 15, 9], fill=fg, outline=dark)
    d.rectangle([8, 9, 15, 17], fill=mid, outline=dark)
    d.line([(6, 14), (20, 7)], fill=hi, width=2)
    d.rectangle([9, 17, 11, 22], fill=fg)
    d.rectangle([13, 17, 15, 22], fill=fg)
    save_icon("unit_infantry", im)

    # 2. Motorized (armored truck)
    im, d = new_icon()
    d.rectangle([3, 8, 15, 16], fill=mid, outline=dark)
    d.rectangle([15, 10, 21, 16], fill=fg, outline=dark)
    d.rectangle([16, 11, 19, 13], fill=(90, 190, 245, 255))
    d.ellipse([5, 15, 9, 19], fill=dark, outline=hi)
    d.ellipse([15, 15, 19, 19], fill=dark, outline=hi)
    save_icon("unit_motorized", im)

    # 3. Artillery (SPG cannon)
    im, d = new_icon()
    d.rectangle([4, 13, 19, 19], fill=mid, outline=dark)
    d.rectangle([7, 9, 15, 13], fill=fg, outline=dark)
    d.line([(13, 10), (22, 4)], fill=hi, width=2)
    for x in (6, 10, 14, 17):
        d.ellipse([x - 1, 17, x + 1, 19], fill=dark)
    save_icon("unit_artillery", im)

    # 4. MLRS (RSZO launcher)
    im, d = new_icon()
    d.rectangle([3, 13, 20, 19], fill=mid, outline=dark)
    d.polygon([(5, 13), (14, 5), (17, 7), (9, 13)], fill=accent, outline=dark)
    d.line([(15, 5), (21, 2)], fill=(255, 110, 70, 255), width=2)
    d.ellipse([5, 17, 9, 21], fill=dark, outline=hi)
    d.ellipse([14, 17, 18, 21], fill=dark, outline=hi)
    save_icon("unit_mlrs", im)

    # 5. IFV / APC
    im, d = new_icon()
    d.polygon([(3, 15), (6, 10), (19, 10), (21, 15), (19, 18), (5, 18)], fill=fg, outline=dark)
    d.rectangle([9, 7, 15, 10], fill=mid, outline=dark)
    d.line([(15, 8), (22, 7)], fill=hi, width=1)
    save_icon("unit_ifv", im)

    # 6-8. Light, Medium, Main Battle Tank (MBT)
    for tag, hull_w, barrel_w in [("light_tank", 14, 6), ("medium_tank", 16, 8), ("mbt", 18, 10)]:
        im, d = new_icon()
        x0 = (24 - hull_w) // 2
        d.rectangle([x0, 13, x0 + hull_w, 19], fill=mid, outline=dark)
        d.rectangle([x0 + 3, 9, x0 + hull_w - 4, 13], fill=fg, outline=dark)
        d.line([(x0 + hull_w - 4, 10), (min(23, x0 + hull_w - 4 + barrel_w), 10)], fill=hi, width=2)
        if tag == "mbt":
            d.rectangle([x0 + 1, 13, x0 + hull_w - 1, 14], fill=accent)
        for wx in range(x0 + 2, x0 + hull_w - 1, 3):
            d.point((wx, 17), fill=dark)
        save_icon(f"unit_{tag}", im)

    # 9. Attack Helicopter
    im, d = new_icon()
    d.line([(4, 6), (20, 6)], fill=hi, width=1)
    d.line([(12, 6), (12, 10)], fill=mid, width=2)
    d.polygon([(4, 12), (10, 10), (19, 11), (22, 14), (11, 15)], fill=fg, outline=dark)
    d.line([(2, 10), (5, 14)], fill=accent, width=2)
    d.rectangle([13, 15, 18, 17], fill=accent)
    save_icon("unit_attack_heli", im)

    # 10. Transport Helicopter
    im, d = new_icon()
    d.line([(3, 6), (21, 6)], fill=hi, width=1)
    d.line([(12, 6), (12, 9)], fill=mid, width=2)
    d.rectangle([7, 9, 19, 16], fill=fg, outline=dark)
    d.line([(3, 11), (7, 12)], fill=mid, width=2)
    d.line([(8, 18), (18, 18)], fill=mid, width=1)
    save_icon("unit_transport_heli", im)

    # 11. UAV / Drone
    im, d = new_icon()
    d.line([(2, 12), (22, 12)], fill=fg, width=2)
    d.polygon([(12, 4), (15, 14), (12, 20), (9, 14)], fill=hi, outline=dark)
    d.point((12, 8), fill=accent)
    save_icon("unit_uav", im)

    # 12. Fighter Jet
    im, d = new_icon()
    d.polygon([(12, 2), (15, 9), (22, 15), (14, 15), (16, 21), (12, 19), (8, 21), (10, 15), (2, 15), (9, 9)], fill=fg, outline=dark)
    d.rectangle([11, 6, 13, 9], fill=(90, 210, 255, 255))
    save_icon("unit_fighter", im)

    # 13. Strategic Bomber
    im, d = new_icon()
    d.polygon([(12, 2), (14, 8), (23, 13), (23, 15), (14, 13), (14, 19), (18, 22), (6, 22), (10, 19), (10, 13), (1, 15), (1, 13), (10, 8)], fill=hi, outline=dark)
    save_icon("unit_bomber", im)

    # 14. Submarine
    im, d = new_icon()
    d.ellipse([2, 11, 22, 18], fill=mid, outline=dark)
    d.rectangle([10, 7, 14, 12], fill=fg, outline=dark)
    d.line([(12, 4), (12, 7)], fill=hi, width=1)
    save_icon("unit_submarine", im)

    # 15-17. Destroyer, Cruiser, Aircraft Carrier
    for tag, h_len in [("destroyer", 16), ("cruiser", 19), ("carrier", 22)]:
        im, d = new_icon()
        x0 = (24 - h_len) // 2
        d.polygon([(x0, 13), (x0 + h_len, 13), (x0 + h_len - 2, 19), (x0 + 2, 19)], fill=mid, outline=dark)
        if tag == "carrier":
            d.rectangle([x0 + 1, 11, x0 + h_len - 1, 13], fill=fg, outline=dark)
            d.rectangle([x0 + h_len - 6, 7, x0 + h_len - 3, 11], fill=hi, outline=dark)
            d.line([(x0 + 3, 12), (x0 + h_len - 7, 12)], fill=accent, width=1)
        else:
            d.rectangle([9, 8, 15, 13], fill=fg, outline=dark)
            d.line([(12, 4), (12, 8)], fill=hi, width=1)
            if tag == "cruiser":
                d.rectangle([6, 10, 9, 13], fill=accent)
        save_icon(f"unit_{tag}", im)

    # Map & Building icons: Capital star, City, Bunker, Housing, Nuke Silo
    im, d = new_icon(16)
    d.polygon([(8, 1), (10, 6), (15, 6), (11, 9), (12, 14), (8, 11), (4, 14), (5, 9), (1, 6), (6, 6)], fill=(250, 204, 21, 255), outline=dark)
    save_icon("icon_capital", im)

    im, d = new_icon(16)
    d.rectangle([4, 4, 12, 12], fill=(226, 232, 240, 255), outline=dark)
    d.rectangle([6, 6, 10, 10], fill=(30, 41, 59, 255))
    save_icon("icon_city", im)

    im, d = new_icon(16)
    d.polygon([(2, 13), (4, 6), (12, 6), (14, 13)], fill=(148, 163, 184, 255), outline=dark)
    d.rectangle([5, 8, 11, 10], fill=dark)
    save_icon("icon_bunker", im)

    im, d = new_icon(16)
    d.rectangle([2, 6, 8, 14], fill=(100, 195, 140, 255), outline=dark)
    d.rectangle([8, 3, 14, 14], fill=(74, 222, 128, 255), outline=dark)
    for y in (5, 8, 11):
        d.point((10, y), fill=(254, 240, 138, 255))
        d.point((12, y), fill=(254, 240, 138, 255))
    save_icon("icon_housing", im)

    im, d = new_icon(16)
    d.ellipse([2, 2, 14, 14], fill=(250, 204, 21, 255), outline=dark)
    d.pieslice([4, 4, 12, 12], 0, 60, fill=dark)
    d.pieslice([4, 4, 12, 12], 120, 180, fill=dark)
    d.pieslice([4, 4, 12, 12], 240, 300, fill=dark)
    d.ellipse([7, 7, 9, 9], fill=(250, 204, 21, 255))
    save_icon("icon_nuke", im)

    print("Generated all crisp pixel-art sprites in assets/sprites/.")


if __name__ == "__main__":
    main()

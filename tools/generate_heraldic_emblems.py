#!/usr/bin/env python3
"""Generates 24 crisp, symmetrical geometric heraldic SVG emblems (64x64 viewBox) in assets/emblems/.
Loaded via res://assets/emblems/<id>.svg for full game.pck compatibility and dynamic color/outline tinting.
"""

import math
from pathlib import Path

OUT = Path("assets/emblems")

SVG_OPEN = (
    '<svg xmlns="http://www.w3.org/2000/svg" width="64" height="64" viewBox="0 0 64 64">\n'
    '  <g fill="#FFFFFF" stroke="#000000" stroke-width="0" stroke-linejoin="round" stroke-linecap="round">\n'
)
SVG_CLOSE = "  </g>\n</svg>\n"


def star_points(cx: float, cy: float, r_out: float, r_in: float, n: int = 5, rot_deg: float = -90.0) -> str:
    pts = []
    for i in range(n * 2):
        r = r_out if i % 2 == 0 else r_in
        a = math.radians(rot_deg + i * (180.0 / n))
        pts.append(f"{cx + r * math.cos(a):.1f},{cy + r * math.sin(a):.1f}")
    return " ".join(pts)


def build_sun() -> str:
    rays = []
    n = 12
    for i in range(n):
        a0 = math.radians(i * (360.0 / n) - 90.0)
        a_l = math.radians(i * (360.0 / n) - 90.0 - 9.0)
        a_r = math.radians(i * (360.0 / n) - 90.0 + 9.0)
        r_tip = 29.0 if i % 2 == 0 else 24.5
        x0, y0 = 32 + 13.5 * math.cos(a_l), 32 + 13.5 * math.sin(a_l)
        xt, yt = 32 + r_tip * math.cos(a0), 32 + r_tip * math.sin(a0)
        x1, y1 = 32 + 13.5 * math.cos(a_r), 32 + 13.5 * math.sin(a_r)
        rays.append(f'    <polygon points="{x0:.1f},{y0:.1f} {xt:.1f},{yt:.1f} {x1:.1f},{y1:.1f}"/>')
    rays.append('    <circle cx="32" cy="32" r="12.5"/>')
    return "\n".join(rays) + "\n"


def build_gear() -> str:
    pts = []
    n = 8
    for i in range(n):
        base = i * (360.0 / n)
        for ang_off, r in [(-12, 21.5), (-8, 28.0), (8, 28.0), (12, 21.5)]:
            a = math.radians(base + ang_off)
            pts.append(f"{32 + r * math.cos(a):.1f},{32 + r * math.sin(a):.1f}")
    outer = " ".join(pts)
    return (
        f'    <path fill-rule="evenodd" d="M {outer.replace(" ", " L ")} Z '
        'M 32,20 A 12,12 0 1,0 32,44 A 12,12 0 1,0 32,20 Z"/>\n'
        '    <circle cx="32" cy="32" r="5.2"/>\n'
    )


def build_wreath() -> str:
    parts = []
    for side in (-1, 1):
        # Curved stem arc approximated by bold ribbon + 6 symmetrical laurel leaves per side
        for k in range(6):
            t = k / 5.0
            ang = math.radians(150.0 - t * 116.0)
            cx = 32.0 + side * 19.5 * math.sin(ang)
            cy = 34.0 + 19.5 * math.cos(ang)
            # Leaf tilted outward along tangent
            rot = side * (25.0 + t * 55.0)
            parts.append(
                f'    <ellipse cx="{cx:.1f}" cy="{cy:.1f}" rx="4.0" ry="7.4" '
                f'transform="rotate({rot:.1f} {cx:.1f} {cy:.1f})"/>'
            )
    parts.append('    <path d="M 24,52 Q 32,57 40,52 L 43,57 Q 32,61 21,57 Z"/>')
    parts.append(f'    <polygon points="{star_points(32, 12.5, 5.5, 2.3)}"/>')
    return "\n".join(parts) + "\n"


def build_compass() -> str:
    p_card = star_points(32, 32, 29.0, 6.2, 4, -90.0)
    p_inter = star_points(32, 32, 19.0, 5.2, 4, -45.0)
    return (
        f'    <polygon points="{p_inter}"/>\n'
        f'    <polygon points="{p_card}"/>\n'
        '    <circle cx="32" cy="32" r="4.0"/>\n'
    )


EMBLEMS: dict[str, str] = {
    # 1. Imperial Double-Headed Eagle
    "eagle": (
        '    <!-- Left & Right Spread Feathered Wings -->\n'
        '    <path d="M 32,21 L 24,19 L 7,12 L 10,20 L 6,21 L 12,26 L 8,28 L 15,32 L 12,35 L 22,36 L 26,31 Z"/>\n'
        '    <path d="M 32,21 L 40,19 L 57,12 L 54,20 L 58,21 L 52,26 L 56,28 L 49,32 L 52,35 L 42,36 L 38,31 Z"/>\n'
        '    <!-- Twin Eagle Necks & Beaked Heads -->\n'
        '    <path d="M 28,22 L 26,14 L 21,12 L 24,15 L 21,17 L 25,18 L 26,23 Z"/>\n'
        '    <path d="M 36,22 L 38,14 L 43,12 L 40,15 L 43,17 L 39,18 L 38,23 Z"/>\n'
        '    <!-- Imperial Crown above -->\n'
        '    <polygon points="27,10 29,5 32,8 35,5 37,10"/>\n'
        '    <!-- Center Escutcheon Body & Splayed Tail/Talons -->\n'
        '    <path d="M 25,22 L 39,22 L 38,35 L 32,42 L 26,35 Z"/>\n'
        '    <polygon points="32,41 25,53 29,52 32,57 35,52 39,53"/>\n'
        '    <path d="M 26,37 L 19,46 L 22,47 L 26,41 Z"/>\n'
        '    <path d="M 38,37 L 45,46 L 42,47 L 38,41 Z"/>\n'
    ),
    # 2. Heraldic Crowned Lion Crest
    "lion": (
        '    <!-- Bold Heraldic Lion Head & Mane -->\n'
        '    <polygon points="22,12 26,6 32,10 38,6 42,12"/>\n'
        '    <path d="M 32,13 L 43,16 L 51,24 L 49,33 L 53,40 L 45,46 L 41,54 L 32,57 L 23,54 L 19,46 L 11,40 L 15,33 L 13,24 L 21,16 Z"/>\n'
        '    <path fill="#000000" fill-opacity="0.28" d="M 23,24 L 29,26 L 25,30 Z M 41,24 L 35,26 L 39,30 Z M 28,36 L 36,36 L 32,42 Z M 26,45 Q 32,49 38,45 L 35,49 Q 32,51 29,49 Z"/>\n'
    ),
    # 3. Heraldic Heater Shield
    "shield": (
        '    <path fill-rule="evenodd" d="M 13,9 L 51,9 L 51,29 C 51,43 42,52 32,57 C 22,52 13,43 13,29 Z '
        'M 19,15 L 45,15 L 45,28 C 45,39 38,46 32,50 C 26,46 19,39 19,28 Z"/>\n'
        f'    <polygon points="{star_points(32, 30, 9.5, 4.0)}"/>\n'
    ),
    # 4. Classical Laurel Wreath
    "wreath": build_wreath(),
    # 5. Admiralty Naval Anchor
    "anchor": (
        '    <path fill-rule="evenodd" d="M 32,7 A 6,6 0 1,0 32,19 A 6,6 0 1,0 32,7 Z M 32,10.5 A 2.5,2.5 0 1,1 32,15.5 A 2.5,2.5 0 1,1 32,10.5 Z"/>\n'
        '    <rect x="29.5" y="18" width="5" height="34"/>\n'
        '    <rect x="20" y="21" width="24" height="4.5" rx="1.5"/>\n'
        '    <path d="M 12,35 L 18,32 L 19,39 C 22,45 27,49 32,49 C 37,49 42,45 45,39 L 46,32 L 52,35 L 50,44 C 46,52 39,56 32,56 C 25,56 18,52 14,44 Z"/>\n'
    ),
    # 6. Five-Point Sovereign Star
    "star": f'    <polygon points="{star_points(32, 33, 26.5, 10.6)}"/>\n',
    # 7. Radiant Heraldic Sun
    "sun": build_sun(),
    # 8. Sovereign Royal Crown
    "crown": (
        '    <path d="M 9,45 L 7,20 L 19,30 L 24,15 L 32,27 L 40,15 L 45,30 L 57,20 L 55,45 Z"/>\n'
        '    <rect x="10" y="47" width="44" height="7" rx="1.5"/>\n'
        '    <circle cx="7" cy="18" r="2.6"/>\n'
        '    <circle cx="24" cy="13" r="2.8"/>\n'
        '    <circle cx="40" cy="13" r="2.8"/>\n'
        '    <circle cx="57" cy="18" r="2.6"/>\n'
        '    <circle cx="32" cy="11" r="3.2"/>\n'
    ),
    # 9. Upright Broadsword
    "sword": (
        '    <polygon points="32,5 36.5,14 35.5,41 28.5,41 27.5,14"/>\n'
        '    <path d="M 16,39 L 48,39 L 46,44 L 18,44 Z"/>\n'
        '    <rect x="29.5" y="44" width="5" height="10"/>\n'
        '    <circle cx="32" cy="56" r="4.0"/>\n'
    ),
    # 10. Crossed Cavalry Blades
    "crossed_swords": (
        '    <polygon points="10,10 19,13 48,42 43,47 14,18"/>\n'
        '    <polygon points="54,10 45,13 16,42 21,47 50,18"/>\n'
        '    <polygon points="11,43 22,54 25,51 14,40"/>\n'
        '    <polygon points="53,43 42,54 39,51 50,40"/>\n'
        '    <polygon points="10,51 16,45 19,48 13,54"/>\n'
        '    <polygon points="54,51 48,45 45,48 51,54"/>\n'
    ),
    # 11. Industrial Cogwheel / Gear
    "gear": build_gear(),
    # 12. Fortress Tower / Bastion
    "tower": (
        '    <path fill-rule="evenodd" d="M 15,10 L 22,10 L 22,16 L 28,16 L 28,10 L 36,10 L 36,16 L 42,16 L 42,10 L 49,10 '
        'L 49,22 L 45,25 L 45,49 L 51,53 L 51,57 L 13,57 L 13,53 L 19,49 L 19,25 L 15,22 Z '
        'M 27,57 L 27,42 A 5,5 0 0,1 37,42 L 37,57 Z"/>\n'
    ),
    # 13. Stooping Heraldic Falcon
    "falcon": (
        '    <path d="M 32,8 L 37,13 L 35,17 L 56,14 L 51,22 L 56,25 L 44,30 L 49,34 L 37,35 L 35,43 L 41,54 L 32,49 L 23,54 L 29,43 L 27,35 L 15,34 L 20,30 L 8,25 L 13,22 L 8,14 L 29,17 L 27,13 Z"/>\n'
    ),
    # 14. Heraldic Cross Pattee
    "cross": (
        '    <path d="M 21,7 L 43,7 L 36,26 L 57,21 L 57,43 L 38,36 L 43,57 L 21,57 L 26,38 L 7,43 L 7,21 L 28,26 Z"/>\n'
    ),
    # 15. Crescent & Star
    "crescent": (
        '    <path d="M 36,11 A 21,21 0 1,0 36,53 A 16.5,16.5 0 1,1 36,11 Z"/>\n'
        f'    <polygon points="{star_points(44, 32, 9.5, 3.8)}"/>\n'
    ),
    # 16. Heraldic Oak Branch
    "oak": (
        '    <rect x="30" y="32" width="4" height="24" rx="1.5"/>\n'
        '    <path d="M 32,7 L 38,14 L 36,17 L 41,22 L 37,26 L 39,31 L 32,34 L 25,31 L 27,26 L 23,22 L 28,17 L 26,14 Z"/>\n'
        '    <path d="M 31,37 L 22,30 L 18,32 L 13,28 L 11,34 L 15,39 L 12,43 L 20,46 L 24,42 L 31,42 Z"/>\n'
        '    <path d="M 33,37 L 42,30 L 46,32 L 51,28 L 53,34 L 49,39 L 52,43 L 44,46 L 40,42 L 33,42 Z"/>\n'
    ),
    # 17. Armillary Globe
    "globe": (
        '    <path fill-rule="evenodd" d="M 32,8 A 24,24 0 1,0 32,56 A 24,24 0 1,0 32,8 Z '
        'M 32,12.5 A 19.5,19.5 0 1,1 32,51.5 A 19.5,19.5 0 1,1 32,12.5 Z"/>\n'
        '    <rect x="9" y="30" width="46" height="4"/>\n'
        '    <rect x="30" y="9" width="4" height="46"/>\n'
        '    <path fill-rule="evenodd" d="M 32,9 C 43,14 43,50 32,55 C 21,50 21,14 32,9 Z '
        'M 32,13.5 C 38.5,18 38.5,46 32,50.5 C 25.5,46 25.5,18 32,13.5 Z"/>\n'
    ),
    # 18. Crossed Sovereign Keys
    "keys": (
        '    <g transform="rotate(-42 32 32)">\n'
        '      <path fill-rule="evenodd" d="M 32,42 A 8,8 0 1,0 32,58 A 8,8 0 1,0 32,42 Z M 32,46 A 4,4 0 1,1 32,54 A 4,4 0 1,1 32,46 Z"/>\n'
        '      <rect x="29.5" y="10" width="5" height="33"/>\n'
        '      <rect x="34.5" y="11" width="8" height="4"/>\n'
        '      <rect x="34.5" y="18" width="6.5" height="4"/>\n'
        '    </g>\n'
        '    <g transform="rotate(42 32 32)">\n'
        '      <path fill-rule="evenodd" d="M 32,42 A 8,8 0 1,0 32,58 A 8,8 0 1,0 32,42 Z M 32,46 A 4,4 0 1,1 32,54 A 4,4 0 1,1 32,46 Z"/>\n'
        '      <rect x="29.5" y="10" width="5" height="33"/>\n'
        '      <rect x="21.5" y="11" width="8" height="4"/>\n'
        '      <rect x="23" y="18" width="6.5" height="4"/>\n'
        '    </g>\n'
    ),
    # 19. Maritime Sovereign Trident
    "trident": (
        '    <polygon points="32,6 37,16 34.5,16 34.5,58 29.5,58 29.5,16 27,16"/>\n'
        '    <path d="M 14,12 L 20,19 L 17.5,20 L 18.5,31 C 19,35 23,37 29.5,37 L 29.5,42 C 20,42 14,38 13,30 L 12,19 L 9.5,19 Z"/>\n'
        '    <path d="M 50,12 L 44,19 L 46.5,20 L 45.5,31 C 45,35 41,37 34.5,37 L 34.5,42 C 44,42 50,38 51,30 L 52,19 L 54.5,19 Z"/>\n'
    ),
    # 20. Scales of Justice
    "scales": (
        '    <rect x="29.8" y="12" width="4.4" height="40"/>\n'
        '    <polygon points="20,56 44,56 40,51 24,51"/>\n'
        '    <rect x="11" y="15" width="42" height="4" rx="1.5"/>\n'
        '    <circle cx="32" cy="11" r="3.5"/>\n'
        '    <polygon points="15,19 9,35 21,35 15,19" fill-rule="evenodd"/>\n'
        '    <path d="M 7,35 L 23,35 A 8,7 0 0,1 7,35 Z"/>\n'
        '    <polygon points="49,19 43,35 55,35 49,19" fill-rule="evenodd"/>\n'
        '    <path d="M 41,35 L 57,35 A 8,7 0 0,1 41,35 Z"/>\n'
    ),
    # 21. Atomic Science Emblem
    "atom": (
        '    <circle cx="32" cy="32" r="5.5"/>\n'
        '    <path fill="none" stroke="#FFFFFF" stroke-width="3.2" d="M 6,32 A 26,10 0 1,0 58,32 A 26,10 0 1,0 6,32 Z"/>\n'
        '    <path fill="none" stroke="#FFFFFF" stroke-width="3.2" transform="rotate(60 32 32)" d="M 6,32 A 26,10 0 1,0 58,32 A 26,10 0 1,0 6,32 Z"/>\n'
        '    <path fill="none" stroke="#FFFFFF" stroke-width="3.2" transform="rotate(-60 32 32)" d="M 6,32 A 26,10 0 1,0 58,32 A 26,10 0 1,0 6,32 Z"/>\n'
    ),
    # 22. Nautical 8-Point Compass Rose
    "compass": build_compass(),
    # 23. Heraldic Fleur-de-Lis
    "fleur": (
        '    <path d="M 32,7 C 37,15 39,24 35,34 L 29,34 C 25,24 27,15 32,7 Z"/>\n'
        '    <path d="M 28,34 C 22,22 12,21 11,30 C 10,36 16,39 22,37 C 19,35 18,31 20,29 C 22,27 25,30 26,34 Z"/>\n'
        '    <path d="M 36,34 C 42,22 52,21 53,30 C 54,36 48,39 42,37 C 45,35 46,31 44,29 C 42,27 39,30 38,34 Z"/>\n'
        '    <rect x="20" y="36" width="24" height="4.8" rx="1.5"/>\n'
        '    <path d="M 27,41 L 37,41 L 39,51 L 32,57 L 25,51 Z"/>\n'
        '    <path d="M 25,41 L 19,48 L 23,50 L 27,44 Z"/>\n'
        '    <path d="M 39,41 L 45,48 L 41,50 L 37,44 Z"/>\n'
    ),
    # 24. Heraldic Wolf / Lupine Crest
    "wolf": (
        '    <path d="M 18,10 L 26,18 L 38,18 L 46,10 L 48,25 L 54,32 L 47,40 L 45,48 L 32,57 L 19,48 L 17,40 L 10,32 L 16,25 Z"/>\n'
        '    <polygon fill="#000000" fill-opacity="0.28" points="22,27 29,30 24,33"/>\n'
        '    <polygon fill="#000000" fill-opacity="0.28" points="42,27 35,30 40,33"/>\n'
        '    <polygon fill="#000000" fill-opacity="0.28" points="28,43 36,43 32,48"/>\n'
    ),
}


def main() -> None:
    OUT.mkdir(parents=True, exist_ok=True)
    for name, body in EMBLEMS.items():
        svg = SVG_OPEN + body + SVG_CLOSE
        (OUT / f"{name}.svg").write_text(svg, encoding="utf-8")
    print(f"Generated {len(EMBLEMS)} heraldic SVG emblems in {OUT}/")


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""Generates a cohesive set of minimalist 24x24 vector SVG icons (1.5px stroke) for Pixel-War UI.
Replaces 100% of emojis across menus, buttons, HUD counters, and side drawers.
"""

from pathlib import Path

OUT = Path("assets/icons")

HEADER = (
    '<svg xmlns="http://www.w3.org/2000/svg" width="24" height="24" viewBox="0 0 24 24" '
    'fill="none" stroke="{color}" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round">'
)

ICONS = {
    "play": ("#E2E8F0", '<polygon points="6 4 20 12 6 20 6 4"/>'),
    "pause": ("#E2E8F0", '<rect x="6" y="4" width="4" height="16" rx="1"/><rect x="14" y="4" width="4" height="16" rx="1"/>'),
    "save": ("#E2E8F0", '<path d="M19 21H5a2 2 0 0 1-2-2V5a2 2 0 0 1 2-2h11l5 5v11a2 2 0 0 1-2 2z"/><polyline points="17 21 17 13 7 13 7 21"/><polyline points="7 3 7 8 15 8"/>'),
    "load": ("#E2E8F0", '<path d="M21 15v4a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2v-4"/><polyline points="7 10 12 15 17 10"/><line x1="12" y1="15" x2="12" y2="3"/>'),
    "menu": ("#E2E8F0", '<line x1="4" y1="7" x2="20" y2="7"/><line x1="4" y1="12" x2="20" y2="12"/><line x1="4" y1="17" x2="20" y2="17"/>'),
    "close": ("#E2E8F0", '<line x1="18" y1="6" x2="6" y2="18"/><line x1="6" y1="6" x2="18" y2="18"/>'),
    "check": ("#4ADE80", '<polyline points="20 6 9 17 4 12"/>'),
    "refresh": ("#93C5FD", '<polyline points="23 4 23 10 17 10"/><path d="M20.49 15a9 9 0 1 1-2.12-9.36L23 10"/>'),
    "copy": ("#CBD5E1", '<rect x="9" y="9" width="13" height="13" rx="2"/><path d="M5 15H4a2 2 0 0 1-2-2V4a2 2 0 0 1 2-2h9a2 2 0 0 1 2 2v1"/>'),
    "search": ("#94A3B8", '<circle cx="11" cy="11" r="7"/><line x1="21" y1="21" x2="16.65" y2="16.65"/>'),
    "shield": ("#60A5FA", '<path d="M12 22s8-4 8-10V5l-8-3-8 3v7c0 6 8 10 8 10z"/>'),
    "globe": ("#60A5FA", '<circle cx="12" cy="12" r="9"/><line x1="3" y1="12" x2="21" y2="12"/><path d="M12 3a14 14 0 0 1 0 18M12 3a14 14 0 0 0 0 18"/>'),
    "edit": ("#FBBF24", '<path d="M12 20h9"/><path d="M16.5 3.5a2.12 2.12 0 0 1 3 3L7 19l-4 1 1-4L16.5 3.5z"/>'),
    "passport": ("#FCD34D", '<rect x="5" y="3" width="14" height="18" rx="2"/><circle cx="12" cy="10" r="3"/><line x1="8" y1="16" x2="16" y2="16"/>'),
    "cursor": ("#E2E8F0", '<path d="M5 3l14 9-6 1.5L10.5 20 5 3z"/>'),
    "lasso": ("#F87171", '<path d="M7 17a5 5 0 1 1 8.5-3.5c0 2.8-2.7 5-6 5-3.9 0-6.5-2.6-6.5-6.2C3 7.5 7.2 4 12.2 4 17.4 4 21 7.2 21 11.4c0 3.7-3 6.6-7.2 6.6"/><circle cx="7" cy="19" r="1.5"/>'),
    "arrow": ("#FBBF24", '<line x1="5" y1="19" x2="19" y2="5"/><polyline points="10 5 19 5 19 14"/>'),
    "nuke": ("#FB7185", '<circle cx="12" cy="12" r="2.2"/><path d="M12 4a8 8 0 0 1 6.9 4l-3.4 2a4 4 0 0 0-3.5-2V4z"/><path d="M5.1 8A8 8 0 0 1 12 4v4a4 4 0 0 0-3.5 2L5.1 8z"/><path d="M15.5 18.9A8 8 0 0 1 8.5 18.9l2-3.4a4 4 0 0 0 3 0l2 3.4z"/><circle cx="12" cy="12" r="9"/>'),
    "economy": ("#34D399", '<polyline points="22 7 13.5 15.5 8.5 10.5 2 17"/><polyline points="16 7 22 7 22 13"/>'),
    "housing": ("#4ADE80", '<path d="M3 10.5L12 3l9 7.5"/><path d="M5 9.5V20h14V9.5"/><rect x="9.5" y="14" width="5" height="6"/>'),
    "factory": ("#94A3B8", '<path d="M2 20h20V9l-6 4V9l-6 4V4H4v16"/>'),
    "military": ("#F87171", '<path d="M14.5 17.5L3 6V3h3l11.5 11.5"/><path d="M13 19l6-6"/><path d="M16 16l4 4"/><path d="M19 21l2-2"/>'),
    "tech": ("#38BDF8", '<rect x="7" y="7" width="10" height="10" rx="1.5"/><path d="M9 3v4M15 3v4M9 17v4M15 17v4M3 9h4M3 15h4M17 9h4M17 15h4"/>'),
    "diplomacy": ("#FBBF24", '<circle cx="8" cy="9" r="3"/><circle cx="16" cy="9" r="3"/><path d="M3 20c0-3 2.5-5 5-5s5 2 5 5"/><path d="M13 15.5c1-.3 2-.5 3-.5 2.5 0 5 2 5 5"/>'),
    "network": ("#34D399", '<circle cx="12" cy="5" r="2.5"/><circle cx="5" cy="19" r="2.5"/><circle cx="19" cy="19" r="2.5"/><line x1="10.8" y1="7.2" x2="6.2" y2="16.8"/><line x1="13.2" y1="7.2" x2="17.8" y2="16.8"/><line x1="7.5" y1="19" x2="16.5" y2="19"/>'),
    "users": ("#4ADE80", '<circle cx="9" cy="8" r="3.5"/><path d="M2.5 20c0-3.5 3-6 6.5-6s6.5 2.5 6.5 6"/><circle cx="17" cy="9" r="2.5"/><path d="M16.5 14.5c2.5.4 5 2.3 5 5.5"/>'),
    "coins": ("#FACC15", '<ellipse cx="12" cy="7" rx="7" ry="3"/><path d="M5 7v5c0 1.7 3.1 3 7 3s7-1.3 7-3V7"/><path d="M5 12v5c0 1.7 3.1 3 7 3s7-1.3 7-3v-5"/>'),
    "oil": ("#94A3B8", '<path d="M12 3C12 3 6 10.2 6 14.5a6 6 0 0 0 12 0C18 10.2 12 3 12 3z"/>'),
    "steel": ("#CBD5E1", '<polygon points="12 3 21 8 21 16 12 21 3 16 3 8 12 3"/><line x1="12" y1="21" x2="12" y2="12"/><polyline points="21 8 12 12 3 8"/>'),
    "power": ("#FACC15", '<polygon points="13 2 4 14 12 14 11 22 20 10 12 10 13 2"/>'),
    "stability": ("#38BDF8", '<line x1="12" y1="3" x2="12" y2="21"/><line x1="5" y1="7" x2="19" y2="7"/><path d="M5 7l-2.5 6h5L5 7z"/><path d="M19 7l-2.5 6h5L19 7z"/><line x1="8" y1="21" x2="16" y2="21"/>'),
    "crown": ("#FBBF24", '<path d="M3 18h18l-1.5-10-4.5 4-3-6-3 6-4.5-4L3 18z"/>'),
    "bunker": ("#94A3B8", '<path d="M3 19h18v-5l-3-6H6l-3 6v5z"/><line x1="7" y1="13" x2="17" y2="13"/>'),
    "radar": ("#38BDF8", '<circle cx="12" cy="12" r="9"/><circle cx="12" cy="12" r="5"/><line x1="12" y1="12" x2="18.5" y2="5.5"/>'),
    "shelter": ("#4ADE80", '<path d="M12 3l9 7v10H3V10l9-7z"/><line x1="12" y1="10" x2="12" y2="16"/><line x1="9" y1="13" x2="15" y2="13"/>'),
    "lock": ("#64748B", '<rect x="5" y="11" width="14" height="10" rx="2"/><path d="M8 11V7a4 4 0 0 1 8 0v4"/>'),
    "layers": ("#93C5FD", '<polygon points="12 3 21 8 12 13 3 8 12 3"/><polyline points="3 13 12 18 21 13"/><polyline points="3 17 12 22 21 17"/>'),
    "plus": ("#4ADE80", '<line x1="12" y1="5" x2="12" y2="19"/><line x1="5" y1="12" x2="19" y2="12"/>'),
    "back": ("#CBD5E1", '<line x1="19" y1="12" x2="5" y2="12"/><polyline points="12 19 5 12 12 5"/>'),
    "dot_green": ("#22C55E", '<circle cx="12" cy="12" r="6" fill="#22C55E"/>'),
    "dot_amber": ("#F59E0B", '<circle cx="12" cy="12" r="6" fill="#F59E0B"/>'),
    "dot_red": ("#EF4444", '<circle cx="12" cy="12" r="6" fill="#EF4444"/>'),
    "unify": ("#FACC15", '<circle cx="8" cy="12" r="5"/><circle cx="16" cy="12" r="5"/>'),
    "star": ("#FACC15", '<polygon points="12 2 15.1 8.3 22 9.3 17 14.1 18.2 21 12 17.8 5.8 21 7 14.1 2 9.3 8.9 8.3 12 2"/>'),
    "brush": ("#38BDF8", '<path d="M18.4 2.6a2.1 2.1 0 0 1 3 3L11 16l-4 1 1-4L18.4 2.6z"/><path d="M4 20c1.5 0 3-.8 3.5-2.5"/>'),
    "city": ("#E2E8F0", '<rect x="3" y="9" width="7" height="12"/><rect x="10" y="4" width="11" height="17"/><line x1="14" y1="8" x2="17" y2="8"/><line x1="14" y1="12" x2="17" y2="12"/><line x1="14" y1="16" x2="17" y2="16"/>'),
    "base": ("#38BDF8", '<polygon points="12 3 21 8 21 19 3 19 3 8 12 3"/><rect x="9" y="12" width="6" height="7"/><line x1="12" y1="3" x2="12" y2="8"/><line x1="7" y1="10" x2="17" y2="10"/>'),
    "un": ("#60A5FA", '<circle cx="12" cy="11" r="6"/><line x1="6" y1="11" x2="18" y2="11"/><path d="M12 5a9 9 0 0 1 0 12M12 5a9 9 0 0 0 0 12"/><path d="M4 16c2 3.5 5 5 8 5s6-1.5 8-5"/>'),
    "war_analyzer": ("#F87171", '<path d="M3 19h18"/><rect x="5" y="11" width="3" height="8"/><rect x="10.5" y="7" width="3" height="12"/><rect x="16" y="4" width="3" height="15"/>'),
    "peace": ("#4ADE80", '<path d="M4 20V5"/><path d="M4 6h12l-2 4 2 4H4"/><path d="M14 16l2 2 4-4"/>'),
    "deal": ("#FBBF24", '<polyline points="17 2 21 6 17 10"/><path d="M3 11V9a3 3 0 0 1 3-3h15"/><polyline points="7 22 3 18 7 14"/><path d="M21 13v2a3 3 0 0 1-3 3H3"/>'),
    "atk_cautious": ("#6EE7B7", '<path d="M12 21s7-3.5 7-9V6l-7-3-7 3v6c0 5.5 7 9 7 9z"/><polyline points="9 12 12 9 15 12"/><line x1="12" y1="9" x2="12" y2="15"/>'),
    "atk_standard": ("#FBBF24", '<circle cx="12" cy="12" r="7"/><line x1="12" y1="2" x2="12" y2="6"/><line x1="12" y1="18" x2="12" y2="22"/><line x1="2" y1="12" x2="6" y2="12"/><line x1="18" y1="12" x2="22" y2="12"/><circle cx="12" cy="12" r="2"/>'),
    "atk_assault": ("#F87171", '<polyline points="5 17 12 10 19 17"/><polyline points="5 11 12 4 19 11"/><line x1="12" y1="10" x2="12" y2="21"/>'),
    "atk_breakthrough": ("#F59E0B", '<polygon points="13 2 4 13 11 13 9 22 20 10 13 10 13 2"/>'),
    "union": ("#FBBF24", '<path d="M12 21s7-3.5 7-9V5l-7-2.5L5 5v7c0 5.5 7 9 7 9z"/><circle cx="9.5" cy="11" r="2.2"/><circle cx="14.5" cy="11" r="2.2"/>'),
    "map_flag": ("#FCD34D", '<path d="M5 21V4"/><path d="M5 5h12l-2.5 4.5L17 14H5"/>'),
    "sea_waves": ("#60A5FA", '<path d="M2 8c2-2 4-2 6 0s4 2 6 0 4-2 6 0"/><path d="M2 14c2-2 4-2 6 0s4 2 6 0 4-2 6 0"/><path d="M2 20c2-2 4-2 6 0s4 2 6 0 4-2 6 0"/>'),
}


def main() -> None:
    OUT.mkdir(parents=True, exist_ok=True)
    for name, (color, body) in ICONS.items():
        svg = HEADER.format(color=color) + body + "</svg>\n"
        (OUT / f"{name}.svg").write_text(svg, encoding="utf-8")
    print(f"Generated {len(ICONS)} crisp 24x24 minimalist SVG icons in {OUT}/")


if __name__ == "__main__":
    main()

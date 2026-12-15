#!/usr/bin/env python3
"""Downloads open, API-key-free global cartographic datasets into tools/map_data/:
  1. Natural Earth 50m Admin-0 Countries (GeoJSON, Public Domain)
  2. Natural Earth 10m Admin-1 States/Provinces/Oblasts/Republics (GeoJSON, Public Domain)
  3. GeoNames cities15000 (world cities pop >= 15,000 + all capitals, CC-BY)
"""

import urllib.request
import zipfile
from pathlib import Path

OUT_DIR = Path("tools/map_data")

DATASETS = [
    (
        "ne_50m_admin_0_countries.geojson",
        "https://raw.githubusercontent.com/nvkelso/natural-earth-vector/master/geojson/ne_50m_admin_0_countries.geojson",
    ),
    (
        "ne_10m_admin_1_states_provinces.geojson",
        "https://raw.githubusercontent.com/nvkelso/natural-earth-vector/master/geojson/ne_10m_admin_1_states_provinces.geojson",
    ),
    (
        "cities15000.zip",
        "https://download.geonames.org/export/dump/cities15000.zip",
    ),
]


def main() -> None:
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    for fname, url in DATASETS:
        dest = OUT_DIR / fname
        if dest.exists() and dest.stat().st_size > 10000:
            print(f"[CACHED] {dest} ({dest.stat().st_size:,} bytes)")
            continue
        print(f"[DOWNLOAD] {fname} <- {url}")
        req = urllib.request.Request(url, headers={"User-Agent": "PixelWarOpenDataFetcher/1.0"})
        with urllib.request.urlopen(req, timeout=180) as resp:
            data = resp.read()
        dest.write_bytes(data)
        print(f"[SAVED] {dest} ({len(data):,} bytes)")

    zip_path = OUT_DIR / "cities15000.zip"
    if zip_path.exists():
        with zipfile.ZipFile(zip_path, "r") as zf:
            zf.extractall(OUT_DIR)
        txt = OUT_DIR / "cities15000.txt"
        print(f"[EXTRACTED] {txt} ({txt.stat().st_size:,} bytes)")


if __name__ == "__main__":
    main()

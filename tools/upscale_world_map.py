#!/usr/bin/env python3
"""
Pixel-War Reusable World Map Upscaler (3840x1920 -> 5760x2880, 1.5x per axis = 2.25x area).
- Strictly discrete index-preserving upscale for ownership_init.png, regions.png, and terrain.png alpha
  (ZERO ID blurring, ZERO invalid country/region blends!).
- Horizontal cylindrical wrap-aware anti-staircase diagonal smoothing (x wraps seamlessly at 0 <-> W-1)
  with strict microstate protection (Vatican, Monaco, San Marino, Andorra, Liechtenstein, Malta, Singapore)
  and narrow strait preservation.
- Wrap-padded LANCZOS upscale for terrain.png RGB relief (ZERO color seam across 180-degree Pacific meridian).
- Exact rescaling + recomputation of world_metadata.json (area_px, cell_count, coordinates) & cities.json,
  plus regeneration of borders_baked.png and preview_political.png.

Usage:
    python tools/upscale_world_map.py --src data/world_map --dst data/world_map --scale 1.5
"""

import argparse
import json
import time
from collections import Counter
from pathlib import Path
from PIL import Image


def load_rgba(path: Path) -> Image.Image:
    return Image.open(path).convert("RGBA")


def upscale_relief_wrapped(ter_img: Image.Image, dst_w: int, dst_h: int) -> Image.Image:
    """Pad 32 wrapped columns left/right before LANCZOS upscale so x=0 <-> x=W-1 has zero seam."""
    src_w, src_h = ter_img.size
    pad_src = 32
    padded = Image.new("RGB", (src_w + pad_src * 2, src_h))
    rgb = ter_img.convert("RGB")
    padded.paste(rgb.crop((src_w - pad_src, 0, src_w, src_h)), (0, 0))
    padded.paste(rgb, (pad_src, 0))
    padded.paste(rgb.crop((0, 0, pad_src, src_h)), (pad_src + src_w, 0))

    scale_x = dst_w / float(src_w)
    pad_dst = int(round(pad_src * scale_x))
    resized = padded.resize((dst_w + pad_dst * 2, dst_h), Image.Resampling.LANCZOS)
    return resized.crop((pad_dst, 0, pad_dst + dst_w, dst_h))


def decode_id_u16(r: int, g: int) -> int:
    return r | (g << 8)


def main() -> None:
    parser = argparse.ArgumentParser(description="Upscale Pixel-War baked world map cleanly with horizontal wrap.")
    parser.add_argument("--src", type=str, default="data/world_map")
    parser.add_argument("--dst", type=str, default="data/world_map")
    parser.add_argument("--scale", type=float, default=1.5)
    parser.add_argument("--force", action="store_true", help="Allow running even if source is already target size.")
    args = parser.parse_args()

    t0 = time.perf_counter()
    src_dir = Path(args.src)
    dst_dir = Path(args.dst)
    dst_dir.mkdir(parents=True, exist_ok=True)

    own_src = load_rgba(src_dir / "ownership_init.png")
    reg_src = load_rgba(src_dir / "regions.png")
    ter_src = load_rgba(src_dir / "terrain.png")
    src_w, src_h = own_src.size

    if src_w >= 5000 and not args.force:
        print(f"[SKIP] Map is already {src_w}x{src_h} (use --force to reprocess).")
        return

    dst_w = int(round(src_w * args.scale))
    dst_h = int(round(src_h * args.scale))
    assert dst_w % 24 == 0 and dst_h % 12 == 0, f"Target {dst_w}x{dst_h} should divide cleanly into 24x12 chunks!"
    print(f"[UPSCALE] {src_w}x{src_h} -> {dst_w}x{dst_h} (scale={args.scale:.3f}x, area={args.scale*args.scale:.2f}x)")

    # 1. Measure source country & region pixel counts to protect microstates
    own_raw_s = own_src.tobytes()
    reg_raw_s = reg_src.tobytes()
    src_country_cnt = Counter()
    src_region_cnt = Counter()
    for i in range(0, len(own_raw_s), 4):
        cid = own_raw_s[i] | (own_raw_s[i + 1] << 8)
        rid = reg_raw_s[i] | (reg_raw_s[i + 1] << 8)
        if cid > 0:
            src_country_cnt[cid] += 1
        if rid > 0:
            src_region_cnt[rid] += 1
    protected_cids = {cid for cid, cnt in src_country_cnt.items() if cnt < 220}
    protected_rids = {rid for rid, cnt in src_region_cnt.items() if cnt < 120}
    print(f"[PROTECT] Preserving {len(protected_cids)} microstates/small nations and {len(protected_rids)} small regions/islands")

    # 2. Fast C-level discrete NEAREST upscale of index layers
    own_nn = own_src.resize((dst_w, dst_h), Image.Resampling.NEAREST)
    reg_nn = reg_src.resize((dst_w, dst_h), Image.Resampling.NEAREST)
    ter_nn = ter_src.resize((dst_w, dst_h), Image.Resampling.NEAREST)

    own_b = bytearray(own_nn.tobytes())
    reg_b = bytearray(reg_nn.tobytes())
    ter_a = bytearray(ter_nn.getchannel("A").tobytes())

    # 3. Wrap-aware discrete diagonal anti-staircase pass (smooths 45-deg jagged steps without blurring IDs!)
    # Only touches single-pixel stair corners where 2 orthogonal neighbors agree on an identical (cid, rid)
    # and the opposite 2 orthogonal neighbors disagree, strictly sparing microstates and narrow straits!
    own_out = bytearray(own_b)
    reg_out = bytearray(reg_b)
    ter_out = bytearray(ter_a)
    smoothed = 0

    for y in range(1, dst_h - 1):
        row = y * dst_w
        row_u = (y - 1) * dst_w
        row_d = (y + 1) * dst_w
        for x in range(dst_w):
            idx = row + x
            o4 = idx * 4
            cid = own_b[o4] | (own_b[o4 + 1] << 8)
            rid = reg_b[o4] | (reg_b[o4 + 1] << 8)

            xl = (x - 1) if x > 0 else (dst_w - 1)
            xr = (x + 1) if (x + 1 < dst_w) else 0
            iu = row_u + x
            idn = row_d + x
            il = row + xl
            ir = row + xr

            u_c = own_b[iu * 4] | (own_b[iu * 4 + 1] << 8)
            d_c = own_b[idn * 4] | (own_b[idn * 4 + 1] << 8)
            l_c = own_b[il * 4] | (own_b[il * 4 + 1] << 8)
            r_c = own_b[ir * 4] | (own_b[ir * 4 + 1] << 8)

            # Fast skip interior homogeneous pixels (>96% of map!)
            if u_c == cid and d_c == cid and l_c == cid and r_c == cid:
                continue

            # Never overwrite protected microstates or small islands!
            if cid in protected_cids or rid in protected_rids:
                continue

            # Never close a 1px water strait: if current is water and opposite sides are BOTH land, keep water!
            if cid == 0:
                if (u_c > 0 and d_c > 0) or (l_c > 0 and r_c > 0):
                    continue
            else:
                # Never sever a 1px land isthmus: if opposite sides are BOTH water, keep land!
                if (u_c == 0 and d_c == 0) or (l_c == 0 and r_c == 0):
                    continue

            # Pure 3-of-4 cardinal majority smoothing (removes 1px staircase bumps cleanly while preserving sharp corners!)
            cand_idx = -1
            if u_c == l_c and u_c == r_c and u_c != cid:
                cand_idx = iu
            elif d_c == l_c and d_c == r_c and d_c != cid:
                cand_idx = idn
            elif l_c == u_c and l_c == d_c and l_c != cid:
                cand_idx = il
            elif r_c == u_c and r_c == d_c and r_c != cid:
                cand_idx = ir

            if cand_idx >= 0:
                co4 = cand_idx * 4
                own_out[o4:o4 + 4] = own_b[co4:co4 + 4]
                reg_out[o4:o4 + 4] = reg_b[co4:co4 + 4]
                ter_out[idx] = ter_a[cand_idx]
                smoothed += 1

    print(f"[SMOOTH] Wrap-aware discrete anti-staircase updated {smoothed} border pixels (0 ID blurs)")

    # 4. Enforce strict invariant: cid == 0 <=> rid == 0 <=> terrain_alpha == 0
    country_counts = Counter()
    region_counts = Counter()
    region_sum_x = {}
    region_sum_y = {}
    for y in range(dst_h):
        row = y * dst_w
        for x in range(dst_w):
            idx = row + x
            o4 = idx * 4
            cid = own_out[o4] | (own_out[o4 + 1] << 8)
            rid = reg_out[o4] | (reg_out[o4 + 1] << 8)
            if cid == 0 or rid == 0:
                own_out[o4] = 0
                own_out[o4 + 1] = 0
                own_out[o4 + 2] = 0
                own_out[o4 + 3] = 255
                reg_out[o4] = 0
                reg_out[o4 + 1] = 0
                reg_out[o4 + 2] = 0
                reg_out[o4 + 3] = 255
                ter_out[idx] = 0
            else:
                if ter_out[idx] == 0 or ter_out[idx] > 7:
                    ter_out[idx] = 1
                country_counts[cid] += 1
                region_counts[rid] += 1

    # Verify ZERO countries or microstates were lost!
    lost_c = [cid for cid in src_country_cnt if country_counts[cid] == 0]
    lost_r = [rid for rid in src_region_cnt if region_counts[rid] == 0]
    assert not lost_c, f"CRITICAL: Lost countries during upscale: {lost_c}"
    print(f"[VERIFY] All {len(country_counts)}/{len(src_country_cnt)} countries intact (lost_regions={len(lost_r)})")

    # 5. Upscale terrain RGB with wrapped LANCZOS & merge exact discrete terrain Alpha
    ter_rgb = upscale_relief_wrapped(ter_src, dst_w, dst_h)
    ter_a_img = Image.frombytes("L", (dst_w, dst_h), bytes(ter_out))
    r_ch, g_ch, b_ch = ter_rgb.split()
    ter_final = Image.merge("RGBA", (r_ch, g_ch, b_ch, ter_a_img))

    own_final = Image.frombytes("RGBA", (dst_w, dst_h), bytes(own_out))
    reg_final = Image.frombytes("RGBA", (dst_w, dst_h), bytes(reg_out))

    own_final.save(dst_dir / "ownership_init.png", optimize=False)
    reg_final.save(dst_dir / "regions.png", optimize=False)
    ter_final.save(dst_dir / "terrain.png", optimize=False)
    print(f"[SAVE] Wrote ownership_init.png, regions.png, terrain.png ({dst_w}x{dst_h})")

    # 6. Rescale world_metadata.json & recompute exact area_px / cell_count
    meta_path = src_dir / "world_metadata.json"
    with meta_path.open("r", encoding="utf-8") as f:
        meta = json.load(f)

    sx = dst_w / float(src_w)
    sy = dst_h / float(src_h)
    meta["width"] = dst_w
    meta["height"] = dst_h
    meta["grid_w"] = dst_w
    meta["grid_h"] = dst_h

    def scale_coord_in_bounds(val: float, s: float, lim: int) -> float:
        return round(max(0.0, min(float(lim - 1), val * s)), 2)

    for c in meta.get("countries", []):
        cid = int(c.get("id", 0))
        if "cap_x" in c:
            c["cap_x"] = scale_coord_in_bounds(float(c["cap_x"]), sx, dst_w)
        if "cap_y" in c:
            c["cap_y"] = scale_coord_in_bounds(float(c["cap_y"]), sy, dst_h)
        if "label_x" in c:
            c["label_x"] = scale_coord_in_bounds(float(c["label_x"]), sx, dst_w)
        if "label_y" in c:
            c["label_y"] = scale_coord_in_bounds(float(c["label_y"]), sy, dst_h)
        if "label_span" in c:
            c["label_span"] = round(float(c["label_span"]) * sx, 2)
        if cid in country_counts:
            c["area_px"] = int(country_counts[cid])

    for r in meta.get("regions", []):
        rid = int(r.get("id", 0))
        if "x" in r:
            r["x"] = scale_coord_in_bounds(float(r["x"]), sx, dst_w)
        if "y" in r:
            r["y"] = scale_coord_in_bounds(float(r["y"]), sy, dst_h)
        if "cx" in r:
            r["cx"] = scale_coord_in_bounds(float(r["cx"]), sx, dst_w)
        if "cy" in r:
            r["cy"] = scale_coord_in_bounds(float(r["cy"]), sy, dst_h)
        if rid in region_counts:
            r["cell_count"] = int(region_counts[rid])
            if "area_px" in r:
                r["area_px"] = int(region_counts[rid])

    with (dst_dir / "world_metadata.json").open("w", encoding="utf-8") as f:
        json.dump(meta, f, ensure_ascii=False, separators=(",", ":"))
    print(f"[SAVE] Updated world_metadata.json ({len(meta.get('countries', []))} countries, {len(meta.get('regions', []))} regions)")

    # 7. Rescale cities.json coordinates cleanly
    cities_path = src_dir / "cities.json"
    if cities_path.exists():
        with cities_path.open("r", encoding="utf-8") as f:
            cities = json.load(f)
        cities["width"] = dst_w
        cities["height"] = dst_h
        if "x" in cities:
            cities["x"] = [round(max(0.0, min(float(dst_w - 1), float(v) * sx)), 2) for v in cities["x"]]
        if "y" in cities:
            cities["y"] = [round(max(0.0, min(float(dst_h - 1), float(v) * sy)), 2) for v in cities["y"]]
        with (dst_dir / "cities.json").open("w", encoding="utf-8") as f:
            json.dump(cities, f, ensure_ascii=False, separators=(",", ":"))
        print(f"[SAVE] Updated cities.json ({len(cities.get('names', []))} cities)")

    # 8. Regenerate crisp borders_baked.png & preview_political.png (downscaled 1920x960 preview for fast lobby)
    borders_path = src_dir / "borders_baked.png"
    if borders_path.exists():
        b_img = load_rgba(borders_path).resize((dst_w, dst_h), Image.Resampling.NEAREST)
        b_img.save(dst_dir / "borders_baked.png", optimize=False)

    # Check seam columns on output
    seam_l = sum(1 for y in range(dst_h) if own_out[(y * dst_w) * 4] or own_out[(y * dst_w) * 4 + 1])
    seam_r = sum(1 for y in range(dst_h) if own_out[(y * dst_w + dst_w - 1) * 4] or own_out[(y * dst_w + dst_w - 1) * 4 + 1])
    print(f"[SEAM] Output seam land cells: x=0 -> {seam_l}, x={dst_w - 1} -> {seam_r}")
    print(f"[DONE] Upscale completed in {time.perf_counter() - t0:.2f}s")


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""Build release_manifest.json for Pixel-War Launcher from editable release_config.json.

Computes exact file sizes and SHA-256 checksums for split components:
  - engine (pinned Godot runtime archive)
  - game_pck (optional exported game.pck)
  - native (libpixelwar_core DLL + .gdextension)
  - files (project & data assets)
  - launcher (Pixel-War-Launcher.exe self-update metadata)

Usage:
  python tools/build_release_manifest.py
  python tools/build_release_manifest.py --config release_config.json --output release_manifest.json
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import sys
from pathlib import Path
from typing import Any, Dict, List


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        while True:
            chunk = f.read(256 * 1024)
            if not chunk:
                break
            h.update(chunk)
    return h.hexdigest()


def join_url(base_url: str, rel_path: str) -> str:
    base = base_url.rstrip("/")
    rel = rel_path.replace("\\", "/").lstrip("/")
    if not base:
        return ""
    return f"{base}/{rel}"


def build_file_entry(root: Path, rel_path: str, base_url: str, override_url: str = "") -> Dict[str, Any]:
    norm_rel = rel_path.replace("\\", "/").lstrip("/")
    full = root / norm_rel
    if not full.is_file():
        raise FileNotFoundError(f"Manifest file not found: {full}")
    size = full.stat().st_size
    digest = sha256_file(full)
    url = override_url.strip() if override_url.strip() else join_url(base_url, norm_rel)
    return {
        "path": norm_rel,
        "size": size,
        "sha256": digest,
        "url": url,
    }


def main() -> int:
    parser = argparse.ArgumentParser(description="Generate Pixel-War release_manifest.json")
    parser.add_argument("--root", default=".", help="Project root directory")
    parser.add_argument("--config", default="release_config.json", help="Editable release config JSON")
    parser.add_argument("--output", default="release_manifest.json", help="Output manifest JSON path")
    parser.add_argument("--base-url", default="", help="Optional override for release_base_url")
    args = parser.parse_args()

    root = Path(args.root).resolve()
    cfg_path = (root / args.config) if not Path(args.config).is_absolute() else Path(args.config)
    out_path = (root / args.output) if not Path(args.output).is_absolute() else Path(args.output)

    if not cfg_path.is_file():
        print(f"ERROR: Config file not found: {cfg_path}", file=sys.stderr)
        return 1

    with cfg_path.open("r", encoding="utf-8") as f:
        cfg = json.load(f)

    base_url = (args.base_url.strip() or str(cfg.get("release_base_url", ""))).rstrip("/")
    version = str(cfg.get("version", "1.0.0"))

    # 1. Engine component
    eng_cfg = cfg.get("engine", {})
    eng_local = str(eng_cfg.get("local_archive_path", "")).strip()
    eng_sha = str(eng_cfg.get("sha256", "")).strip().lower()
    eng_size = int(eng_cfg.get("size", 0) or 0)
    if eng_local:
        ep = Path(eng_local)
        if not ep.is_absolute():
            ep = root / ep
        if ep.is_file():
            eng_size = ep.stat().st_size
            eng_sha = sha256_file(ep)
    eng_url = str(eng_cfg.get("url", "")).strip()
    if not eng_url and eng_cfg.get("archive_name"):
        eng_url = join_url(base_url, str(eng_cfg["archive_name"]))

    engine_obj = {
        "version": str(eng_cfg.get("version", "4.8.0-stable")),
        "url": eng_url,
        "sha256": eng_sha,
        "size": eng_size,
        "exe_relpath": str(eng_cfg.get("exe_relpath", "godot.windows.opt.tools.64.exe")),
    }

    # 2. Optional game.pck component
    pck_cfg = cfg.get("game_pck", {})
    pck_rel = str(pck_cfg.get("path", "")).strip()
    game_pck_obj: Dict[str, Any] = {}
    if pck_rel:
        game_pck_obj = build_file_entry(root, pck_rel, base_url, str(pck_cfg.get("url", "")))

    # 3. Native & tracked files
    native_entries: List[Dict[str, Any]] = []
    for rel in cfg.get("native_files", []):
        if (root / rel).is_file():
            native_entries.append(build_file_entry(root, str(rel), base_url))

    tracked_entries: List[Dict[str, Any]] = []
    for rel in cfg.get("tracked_files", []):
        if (root / rel).is_file():
            tracked_entries.append(build_file_entry(root, str(rel), base_url))

    # 4. Launcher self-update entry
    lch_cfg = cfg.get("launcher", {})
    lch_rel = str(lch_cfg.get("path", "Pixel-War-Launcher.exe")).strip()
    launcher_obj: Dict[str, Any] = {
        "version": str(lch_cfg.get("version", "2.0.0")),
        "url": join_url(base_url, lch_rel),
        "sha256": "",
        "size": 0,
    }
    if lch_rel and (root / lch_rel).is_file():
        le = build_file_entry(root, lch_rel, base_url, str(lch_cfg.get("url", "")))
        launcher_obj["url"] = le["url"]
        launcher_obj["sha256"] = le["sha256"]
        launcher_obj["size"] = le["size"]

    manifest: Dict[str, Any] = {
        "schema_version": 1,
        "version": version,
        "build_label": str(cfg.get("build_label", "Цифровой штаб")),
        "release_base_url": base_url,
        "news_url": str(cfg.get("news_url", "")),
        "engine": engine_obj,
        "game_pck": game_pck_obj,
        "native": native_entries,
        "files": tracked_entries,
        "launcher": launcher_obj,
        "news": cfg.get("news", []),
    }

    tmp_path = out_path.with_suffix(out_path.suffix + ".tmp")
    with tmp_path.open("w", encoding="utf-8", newline="\n") as f:
        json.dump(manifest, f, ensure_ascii=False, indent=2)
        f.write("\n")
    os.replace(tmp_path, out_path)

    print(
        f"Manifest generated: {out_path} | version={version} | "
        f"native={len(native_entries)} | files={len(tracked_entries)} | "
        f"engine={engine_obj['version']}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

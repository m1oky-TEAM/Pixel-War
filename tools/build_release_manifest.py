#!/usr/bin/env python3
"""
Builds and validates release_manifest.json (manifest_version = 2) for Pixel-War Launcher.

Supports two modes:
  1. Packaged release mode (--artifacts-dir <dir>):
     Scans flat release artifacts (game.pck, libpixelwar_core.*.dll/.so,
     pixelwar_core.gdextension, Pixel-War-Launcher.exe, optional Godot zip)
     and writes GitHub-Releases-compatible flat asset URLs with target install paths.
  2. Workspace dev mode (--root <repo_root>, default):
     Generates manifest directly from local workspace binaries and tracked files.
"""

from __future__ import annotations

import argparse
import datetime as dt
import hashlib
import json
import os
import re
import sys
from pathlib import Path
from typing import Any

HEX64_RE = re.compile(r"^[0-9a-f]{64}$")
SAFE_REL_RE = re.compile(r"^[A-Za-z0-9._/\-]+$")


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        while True:
            chunk = f.read(256 * 1024)
            if not chunk:
                break
            h.update(chunk)
    return h.hexdigest().lower()


def validate_rel_path(rel_path: str) -> str:
    norm = rel_path.replace("\\", "/").lstrip("/")
    if not norm or ".." in norm.split("/") or ":" in norm:
        raise ValueError(f"Unsafe relative path in manifest: {rel_path!r}")
    return norm


def join_url(base_url: str, asset_name: str) -> str:
    if not base_url:
        return ""
    return base_url.rstrip("/") + "/" + asset_name.lstrip("/")


def load_json_if_exists(path: Path) -> dict[str, Any]:
    if not path.is_file():
        return {}
    return json.loads(path.read_text(encoding="utf-8"))


def parse_changelog_lines(text: str) -> list[str]:
    lines: list[str] = []
    for raw in text.splitlines():
        s = raw.strip()
        if not s:
            continue
        if s.startswith(("- ", "* ", "• ")):
            s = s[2:].strip()
        if s:
            lines.append(s)
    return lines


def validate_manifest(data: dict[str, Any]) -> list[str]:
    errors: list[str] = []
    if not isinstance(data.get("manifest_version"), int) or data["manifest_version"] < 2:
        errors.append("manifest_version must be integer >= 2")
    if not isinstance(data.get("version"), str) or not data["version"].strip():
        errors.append("version must be a non-empty string")
    if data.get("channel") not in ("stable", "dev"):
        errors.append("channel must be 'stable' or 'dev'")

    eng = data.get("engine")
    if not isinstance(eng, dict) or not eng.get("version") or not eng.get("exe_relpath"):
        errors.append("engine must define version and exe_relpath")
    else:
        try:
            validate_rel_path(str(eng["exe_relpath"]))
        except ValueError as e:
            errors.append(str(e))
        if eng.get("sha256") and not HEX64_RE.match(str(eng["sha256"]).lower()):
            errors.append("engine.sha256 must be 64 lowercase hex characters when present")

    def check_entry(label: str, entry: dict[str, Any], require_path: bool = True) -> None:
        if not isinstance(entry, dict):
            errors.append(f"{label} must be an object")
            return
        if require_path:
            p = entry.get("path", "")
            try:
                validate_rel_path(str(p))
            except ValueError as e:
                errors.append(f"{label}: {e}")
        sha = str(entry.get("sha256", "")).lower()
        if sha and not HEX64_RE.match(sha):
            errors.append(f"{label}.sha256 invalid")
        sz = entry.get("size", 0)
        if not isinstance(sz, int) or sz < 0:
            errors.append(f"{label}.size must be non-negative int")

    gp = data.get("game_pck")
    if isinstance(gp, dict) and gp:
        check_entry("game_pck", gp, require_path=True)

    nat = data.get("native")
    if isinstance(nat, dict):
        plats = nat.get("platforms", {})
        if not isinstance(plats, dict):
            errors.append("native.platforms must be an object")
        else:
            for plat_name, entries in plats.items():
                if not isinstance(entries, list):
                    errors.append(f"native.platforms.{plat_name} must be a list")
                    continue
                for idx, item in enumerate(entries):
                    check_entry(f"native.platforms.{plat_name}[{idx}]", item, require_path=True)

    lnc = data.get("launcher")
    if isinstance(lnc, dict) and lnc:
        check_entry("launcher", lnc, require_path=False)
        if not lnc.get("version"):
            errors.append("launcher.version is required when launcher block is present")

    files = data.get("files", [])
    if not isinstance(files, list):
        errors.append("files must be a list")
    else:
        for idx, item in enumerate(files):
            check_entry(f"files[{idx}]", item, require_path=True)

    return errors


def build_file_entry(
    file_path: Path,
    install_rel_path: str,
    base_url: str,
    flat_asset_name: str | None = None,
) -> dict[str, Any]:
    norm_rel = validate_rel_path(install_rel_path)
    asset_name = flat_asset_name if flat_asset_name else Path(norm_rel).name
    return {
        "path": norm_rel,
        "asset_name": asset_name,
        "size": file_path.stat().st_size,
        "sha256": sha256_file(file_path),
        "url": join_url(base_url, asset_name),
    }


def main() -> int:
    ap = argparse.ArgumentParser(description="Build Pixel-War release_manifest.json (v2).")
    ap.add_argument("--root", default="", help="Repository root directory")
    ap.add_argument("--artifacts-dir", default="", help="Directory containing built release artifacts")
    ap.add_argument("--config", default="", help="Path to launcher_config.json")
    ap.add_argument("--version", default="", help="Game release version (e.g. 0.5.0)")
    ap.add_argument("--channel", choices=["stable", "dev"], default="stable", help="Release channel")
    ap.add_argument("--base-url", default="", help="Base URL where flat release assets are hosted")
    ap.add_argument("--changelog", default="", help="Changelog text for this release")
    ap.add_argument("--changelog-file", default="", help="Path to text/markdown changelog file")
    ap.add_argument("--changelog-title", default="", help="Headline title for this release entry")
    ap.add_argument("--min-launcher-version", default="", help="Minimum compatible launcher version")
    ap.add_argument("--launcher-version", default="", help="Launcher binary version")
    ap.add_argument("--engine-version", default="", help="Pinned Godot runtime version")
    ap.add_argument("--engine-url", default="", help="Godot runtime archive URL")
    ap.add_argument("--engine-sha256", default="", help="Godot runtime archive SHA-256")
    ap.add_argument("--engine-size", type=int, default=-1, help="Godot runtime archive size in bytes")
    ap.add_argument("--engine-exe", default="", help="Relative path of Godot exe inside runtime/")
    ap.add_argument("--engine-archive", default="", help="Local path to Godot zip to hash automatically")
    ap.add_argument("--core-build-hash", default="", help="Optional native core build hash override")
    ap.add_argument("--commit-sha", default="", help="Git commit SHA associated with this build")
    ap.add_argument("--build-number", type=int, default=0, help="Monotonic CI build number")
    ap.add_argument("--existing-manifest", default="", help="Previous manifest to preserve changelog history")
    ap.add_argument("--output", default="", help="Output release_manifest.json path")
    ap.add_argument("--validate-only", default="", help="Validate an existing manifest file and exit")
    args = ap.parse_args()

    if args.validate_only:
        p = Path(args.validate_only).resolve()
        data = json.loads(p.read_text(encoding="utf-8"))
        errs = validate_manifest(data)
        if errs:
            for e in errs:
                print(f"[ERROR] {e}", file=sys.stderr)
            return 1
        print(f"[OK] Valid manifest v{data.get('manifest_version')}: {p}")
        return 0

    script_root = Path(__file__).resolve().parents[1]
    root = Path(args.root).resolve() if args.root else script_root
    artifacts_dir = Path(args.artifacts_dir).resolve() if args.artifacts_dir else None

    cfg_path = Path(args.config).resolve() if args.config else (root / "launcher_config.json")
    cfg = load_json_if_exists(cfg_path)
    legacy_cfg = load_json_if_exists(root / "release_config.json")

    version = args.version.strip() or str(legacy_cfg.get("version") or "0.5.0")
    channel = args.channel
    min_launcher_ver = args.min_launcher_version.strip() or str(cfg.get("min_launcher_version") or "2.1.0")
    launcher_ver = args.launcher_version.strip() or str(cfg.get("launcher_version") or min_launcher_ver)

    base_url = args.base_url.strip()
    if not base_url:
        tag = "dev-latest" if channel == "dev" else f"v{version}"
        # Derive repo releases base from launcher_config.json if possible
        stable_m = str(cfg.get("releases_manifest_url", {}).get("stable", ""))
        m = re.match(r"^(https?://[^/]+/[^/]+/[^/]+/releases)/", stable_m)
        if m:
            base_url = f"{m.group(1)}/download/{tag}"
        else:
            base_url = str(legacy_cfg.get("release_base_url", "")).rstrip("/")

    # Engine block
    eng_cfg = dict(cfg.get("engine") or legacy_cfg.get("engine") or {})
    eng_version = args.engine_version.strip() or str(eng_cfg.get("version") or "4.5.1-stable")
    eng_archive_name = str(eng_cfg.get("archive_name") or f"Godot_v{eng_version}_win64.exe.zip")
    eng_url = args.engine_url.strip() or str(eng_cfg.get("url") or "")
    eng_exe = args.engine_exe.strip() or str(eng_cfg.get("exe_relpath") or f"Godot_v{eng_version}_win64.exe")
    eng_sha = args.engine_sha256.strip().lower() or str(eng_cfg.get("sha256") or "").lower()
    eng_size = args.engine_size if args.engine_size >= 0 else int(eng_cfg.get("size") or 0)

    local_eng_zip: Path | None = None
    if args.engine_archive:
        local_eng_zip = Path(args.engine_archive).resolve()
    elif artifacts_dir and (artifacts_dir / eng_archive_name).is_file():
        local_eng_zip = artifacts_dir / eng_archive_name
    if local_eng_zip and local_eng_zip.is_file():
        eng_sha = sha256_file(local_eng_zip)
        eng_size = local_eng_zip.stat().st_size

    engine_block = {
        "version": eng_version,
        "archive_name": eng_archive_name,
        "url": eng_url,
        "sha256": eng_sha,
        "size": eng_size,
        "exe_relpath": validate_rel_path(eng_exe),
    }

    # Locate game_pck, native libraries, launcher exe
    search_roots: list[Path] = []
    if artifacts_dir:
        search_roots.append(artifacts_dir)
    search_roots.append(root)

    def find_artifact(candidates: list[str]) -> Path | None:
        for base in search_roots:
            for rel in candidates:
                p = base / rel
                if p.is_file():
                    return p
        return None

    game_pck_block: dict[str, Any] = {}
    pck_file = find_artifact(["game.pck", "Pixel-War.pck"])
    if pck_file:
        game_pck_block = build_file_entry(pck_file, "game.pck", base_url, flat_asset_name="game.pck")

    win_native: list[dict[str, Any]] = []
    linux_native: list[dict[str, Any]] = []
    core_build_hash = args.core_build_hash.strip()

    dll_name = "libpixelwar_core.windows.template_release.x86_64.dll"
    dll_file = find_artifact([dll_name, f"bin/{dll_name}"])
    if dll_file:
        entry = build_file_entry(dll_file, f"bin/{dll_name}", base_url, flat_asset_name=dll_name)
        win_native.append(entry)
        if not core_build_hash:
            core_build_hash = entry["sha256"][:12]

    gdext_file = find_artifact(["pixelwar_core.gdextension"])
    if gdext_file:
        win_native.append(
            build_file_entry(gdext_file, "pixelwar_core.gdextension", base_url, flat_asset_name="pixelwar_core.gdextension")
        )

    so_name = "libpixelwar_core.linux.template_release.x86_64.so"
    so_file = find_artifact([so_name, f"bin/{so_name}"])
    if so_file:
        linux_native.append(build_file_entry(so_file, f"bin/{so_name}", base_url, flat_asset_name=so_name))
        if gdext_file:
            linux_native.append(
                build_file_entry(gdext_file, "pixelwar_core.gdextension", base_url, flat_asset_name="pixelwar_core.gdextension")
            )

    native_block: dict[str, Any] = {
        "core_build_hash": core_build_hash,
        "platforms": {
            "windows": win_native,
            "linux": linux_native,
        },
    }

    launcher_block: dict[str, Any] = {}
    exe_name = str(cfg.get("executable_name") or "Pixel-War-Launcher.exe")
    launcher_file = find_artifact([exe_name])
    if launcher_file:
        launcher_block = {
            "version": launcher_ver,
            "asset_name": exe_name,
            "url": join_url(base_url, exe_name),
            "size": launcher_file.stat().st_size,
            "sha256": sha256_file(launcher_file),
        }

    # Additional tracked files (only when no game.pck is packaged)
    extra_files: list[dict[str, Any]] = []
    if not game_pck_block:
        for rel in legacy_cfg.get("tracked_files", []):
            p = root / rel
            if p.is_file():
                extra_files.append(build_file_entry(p, rel, base_url))

    # Build structured changelog / news history
    now_utc = dt.datetime.now(dt.timezone.utc)
    published_at = now_utc.strftime("%Y-%m-%dT%H:%M:%SZ")
    today_str = now_utc.strftime("%Y-%m-%d")

    changelog_text = args.changelog.strip()
    if args.changelog_file:
        cf = Path(args.changelog_file).resolve()
        if cf.is_file():
            changelog_text = cf.read_text(encoding="utf-8").strip()

    prev_manifest_path = (
        Path(args.existing_manifest).resolve()
        if args.existing_manifest
        else (root / "release_manifest.json")
    )
    prev_manifest = load_json_if_exists(prev_manifest_path)

    changelog_entries: list[dict[str, Any]] = []
    if changelog_text:
        bullets = parse_changelog_lines(changelog_text)
        summary = " ".join(bullets[:2]) if bullets else changelog_text
        if len(summary) > 190:
            summary = summary[:187].rstrip() + "..."
        title = args.changelog_title.strip() or (
            f"Обновление v{version} ({'Dev' if channel == 'dev' else 'Stable'})"
        )
        changelog_entries.append(
            {
                "version": version,
                "date": today_str,
                "channel": channel,
                "tag": "DEV" if channel == "dev" else "РЕЛИЗ",
                "title": title,
                "summary": summary,
                "changes": bullets,
            }
        )

    # Carry forward prior changelog / news items (deduplicated by version+title)
    seen_keys: set[tuple[str, str]] = {
        (str(e.get("version", "")), str(e.get("title", ""))) for e in changelog_entries
    }
    prior_list = prev_manifest.get("changelog") or prev_manifest.get("news") or legacy_cfg.get("news") or []
    if isinstance(prior_list, list):
        for item in prior_list:
            if not isinstance(item, dict):
                continue
            k = (str(item.get("version", "")), str(item.get("title", "")))
            if k in seen_keys:
                continue
            seen_keys.add(k)
            changelog_entries.append(
                {
                    "version": str(item.get("version") or ""),
                    "date": str(item.get("date") or today_str),
                    "channel": str(item.get("channel") or "stable"),
                    "tag": str(item.get("tag") or "ОБНОВЛЕНИЕ"),
                    "title": str(item.get("title") or ""),
                    "summary": str(item.get("summary") or ""),
                    "changes": item.get("changes") if isinstance(item.get("changes"), list) else [],
                }
            )
            if len(changelog_entries) >= 12:
                break

    manifest: dict[str, Any] = {
        "manifest_version": 2,
        "min_launcher_version": min_launcher_ver,
        "version": version,
        "channel": channel,
        "commit_sha": args.commit_sha.strip(),
        "build_number": max(0, int(args.build_number)),
        "published_at": published_at,
        "release_base_url": base_url,
        "engine": engine_block,
        "game_pck": game_pck_block,
        "native": native_block,
        "launcher": launcher_block,
        "files": extra_files,
        "changelog": changelog_entries,
        "news": changelog_entries,
    }

    errs = validate_manifest(manifest)
    if errs:
        for e in errs:
            print(f"[ERROR] Manifest validation failed: {e}", file=sys.stderr)
        return 1

    if args.output:
        out_path = Path(args.output).resolve()
    elif artifacts_dir:
        out_path = artifacts_dir / "release_manifest.json"
    else:
        out_path = root / "release_manifest.json"

    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_text(json.dumps(manifest, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")

    print(f"[OK] Wrote {out_path}")
    print(
        f"     version={version} channel={channel} pck={'yes' if game_pck_block else 'no'} "
        f"win_native={len(win_native)} launcher={launcher_block.get('version', 'none')} "
        f"core_hash={core_build_hash or 'n/a'}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

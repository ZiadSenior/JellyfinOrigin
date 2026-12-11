#!/usr/bin/env python3
"""Generate Homebrew Channel / Glasshouse repository feed (apps.json + api/) for Jellyfin Origin."""

import hashlib
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
REPO_URL = "https://github.com/ZiadSenior/JellyfinOrigin"
RAW_BASE = "https://raw.githubusercontent.com/ZiadSenior/JellyfinOrigin/main"


def main() -> None:
    appinfo = json.loads((ROOT / "pkg" / "appinfo.json").read_text(encoding="utf-8"))
    pid = appinfo["id"]
    ver = appinfo["version"]
    title = appinfo.get("title", "Jellyfin Origin")

    ipk_path = ROOT / "dist" / f"{pid}_{ver}_arm.ipk"
    if not ipk_path.is_file():
        raise SystemExit(f"Missing built IPK: {ipk_path}. Run python tools/build_win.py --ipk first.")

    sha256 = hashlib.sha256(ipk_path.read_bytes()).hexdigest()
    short_desc = (ROOT / "tools" / "homebrew" / "shortDescription.txt").read_text(encoding="utf-8").strip()
    full_html = (ROOT / "tools" / "homebrew" / "full_description.html").read_text(encoding="utf-8")

    icon_uri = f"{RAW_BASE}/pkg/largeIcon.png"
    ipk_url = f"{REPO_URL}/releases/download/v{ver}/{pid}_{ver}_arm.ipk"

    manifest = {
        "id": pid,
        "version": ver,
        "type": "native",
        "title": title,
        "appDescription": short_desc,
        "iconUri": icon_uri,
        "sourceUrl": REPO_URL,
        "rootRequired": False,
        "ipkUrl": ipk_url,
        "ipkHash": {"sha256": sha256},
    }

    app_dir = ROOT / "api" / "apps" / pid
    rel_dir = app_dir / "releases"
    rel_dir.mkdir(parents=True, exist_ok=True)

    manifest_json = json.dumps(manifest, indent=2) + "\n"
    (app_dir / "manifest.json").write_text(manifest_json, encoding="utf-8")
    (rel_dir / "latest.json").write_text(manifest_json, encoding="utf-8")
    (app_dir / "full_description.html").write_text(full_html, encoding="utf-8")

    pkg_entry = {
        "id": pid,
        "title": title,
        "iconUri": icon_uri,
        "pool": "main",
        "manifestUrl": f"{RAW_BASE}/api/apps/{pid}/manifest.json",
        "shortDescription": short_desc,
        "fullDescriptionUrl": f"apps/{pid}/full_description.html",
        "manifest": manifest,
    }
    listing = {
        "paging": {"page": 1, "count": 1, "maxPage": 1, "itemsTotal": 1},
        "packages": [pkg_entry],
    }

    (ROOT / "api" / "apps.json").write_text(json.dumps(listing, indent=2) + "\n", encoding="utf-8")

    root_listing = json.loads(json.dumps(listing))
    root_listing["packages"][0]["fullDescriptionUrl"] = f"api/apps/{pid}/full_description.html"
    (ROOT / "apps.json").write_text(json.dumps(root_listing, indent=2) + "\n", encoding="utf-8")

    print(f"Generated Homebrew/Glasshouse repo feed for {pid} v{ver}")
    print(f"  ipkUrl: {ipk_url}")
    print(f"  sha256: {sha256}")


if __name__ == "__main__":
    main()

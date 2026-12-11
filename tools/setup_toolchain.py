#!/usr/bin/env python3
"""Download and extract Zig 0.17.1 (Windows x86_64) and the webOS Buildroot ARM sysroot."""

import json
import os
import posixpath
import shutil
import subprocess
import sys
import tarfile
import urllib.request
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TOOLCHAIN_DIR = ROOT / ".toolchain"
DOWNLOADS_DIR = TOOLCHAIN_DIR / "downloads"
ZIG_DIR = TOOLCHAIN_DIR / "zig"
SYSROOT_DIR = TOOLCHAIN_DIR / "sysroot"

ZIG_VERSION = "0.17.1"
ZIG_URL = f"https://ziglang.org/download/{ZIG_VERSION}/zig-x86_64-windows-{ZIG_VERSION}.zip"
BUILDROOT_API = "https://api.github.com/repos/openlgtv/buildroot-nc4/releases/latest"
BUILDROOT_ASSET_CANDIDATES = (
    "arm-webos-linux-gnueabi_sdk-buildroot-x86_64.tar.gz",
    "arm-webos-linux-gnueabi_sdk-buildroot.tar.gz",
)
SYSROOT_MARKER = "/arm-webos-linux-gnueabi/sysroot/"


def download_file(url: str, dest: Path, headers: dict | None = None) -> None:
    if dest.exists() and dest.stat().st_size > 0:
        print(f"Using cached download: {dest}")
        return
    dest.parent.mkdir(parents=True, exist_ok=True)
    tmp = dest.with_suffix(dest.suffix + ".part")
    print(f"Downloading {url} -> {dest}")
    req = urllib.request.Request(url, headers=headers or {"User-Agent": "jellyfin-origin-setup"})
    with urllib.request.urlopen(req, timeout=120) as resp, open(tmp, "wb") as out:
        total = int(resp.headers.get("Content-Length") or 0)
        read_bytes = 0
        last_pct = -1
        while True:
            chunk = resp.read(1024 * 256)
            if not chunk:
                break
            out.write(chunk)
            read_bytes += len(chunk)
            if total > 0:
                pct = int(read_bytes * 100 / total)
                if pct // 10 != last_pct // 10:
                    last_pct = pct
                    print(f"  {pct}% ({read_bytes // (1024 * 1024)} / {total // (1024 * 1024)} MB)")
    tmp.replace(dest)


def setup_zig() -> None:
    zig_exe = ZIG_DIR / "zig.exe"
    if not zig_exe.exists():
        zip_path = DOWNLOADS_DIR / "zig.zip"
        download_file(ZIG_URL, zip_path)
        if ZIG_DIR.exists():
            shutil.rmtree(ZIG_DIR)
        ZIG_DIR.mkdir(parents=True, exist_ok=True)
        print(f"Extracting {zip_path} -> {ZIG_DIR}")
        with zipfile.ZipFile(zip_path, "r") as zf:
            for info in zf.infolist():
                parts = Path(info.filename).parts
                if len(parts) <= 1:
                    continue
                rel = Path(*parts[1:])
                target = ZIG_DIR / rel
                if info.is_dir():
                    target.mkdir(parents=True, exist_ok=True)
                else:
                    target.parent.mkdir(parents=True, exist_ok=True)
                    with zf.open(info, "r") as src, open(target, "wb") as dst:
                        shutil.copyfileobj(src, dst)
    ver = subprocess.check_output([str(zig_exe), "version"], text=True).strip()
    print(f"Zig version: {ver}")
    if ver != ZIG_VERSION:
        raise RuntimeError(f"Expected Zig {ZIG_VERSION}, got {ver}")


def fetch_sysroot_url() -> str:
    req = urllib.request.Request(BUILDROOT_API, headers={"User-Agent": "jellyfin-origin-setup"})
    with urllib.request.urlopen(req, timeout=60) as resp:
        release = json.loads(resp.read().decode("utf-8"))
    for candidate in BUILDROOT_ASSET_CANDIDATES:
        for asset in release.get("assets", []):
            if asset.get("name") == candidate:
                return asset["browser_download_url"]
    raise RuntimeError(f"None of {BUILDROOT_ASSET_CANDIDATES} found in latest openlgtv/buildroot-nc4 release")


def extract_sysroot_subpath(tar_name: str) -> str | None:
    norm = tar_name.lstrip("./")
    idx = norm.find("arm-webos-linux-gnueabi/sysroot/")
    if idx < 0:
        return None
    rel = norm[idx + len("arm-webos-linux-gnueabi/sysroot/"):].rstrip("/")
    if rel == "usr/include" or rel.startswith("usr/include/") or rel == "usr/lib" or rel.startswith("usr/lib/"):
        return rel
    return None


def resolve_rel_link(symlinks: dict[str, tuple[str, str]], start: str) -> str | None:
    cur = start
    for _ in range(16):
        if cur not in symlinks:
            return cur
        kind, target = symlinks[cur]
        if kind == "hard":
            cur = target
        else:
            if target.startswith("/"):
                cur = posixpath.normpath(target.lstrip("/"))
            else:
                cur = posixpath.normpath(posixpath.join(posixpath.dirname(cur), target))
    return None


def setup_sysroot() -> None:
    required = [
        SYSROOT_DIR / "usr/lib/libSDL2.so",
        SYSROOT_DIR / "usr/lib/libGLESv2.so",
        SYSROOT_DIR / "usr/lib/libz.so",
        SYSROOT_DIR / "usr/include/SDL2/SDL.h",
    ]
    if all(p.is_file() and p.stat().st_size > 0 for p in required):
        print("webOS sysroot already extracted and verified.")
        return

    tar_path = DOWNLOADS_DIR / "webos-sdk.tar.gz"
    if not tar_path.exists() or tar_path.stat().st_size == 0:
        url = fetch_sysroot_url()
        download_file(url, tar_path)

    if SYSROOT_DIR.exists():
        shutil.rmtree(SYSROOT_DIR)
    SYSROOT_DIR.mkdir(parents=True, exist_ok=True)

    print(f"Extracting sysroot headers and libs from {tar_path}...")
    symlinks: dict[str, tuple[str, str]] = {}
    files_extracted = 0

    with tarfile.open(tar_path, "r:gz") as tf:
        for member in tf:
            rel = extract_sysroot_subpath(member.name)
            if not rel:
                continue
            dest = SYSROOT_DIR / rel
            if member.isdir():
                dest.mkdir(parents=True, exist_ok=True)
            elif member.isreg():
                dest.parent.mkdir(parents=True, exist_ok=True)
                src = tf.extractfile(member)
                if src is not None:
                    with src, open(dest, "wb") as out:
                        shutil.copyfileobj(src, out)
                    files_extracted += 1
            elif member.issym():
                symlinks[rel] = ("sym", member.linkname)
            elif member.islnk():
                target_rel = extract_sysroot_subpath(member.linkname)
                if target_rel:
                    symlinks[rel] = ("hard", target_rel)

    print(f"Extracted {files_extracted} regular files; resolving {len(symlinks)} symlinks/hardlinks...")
    resolved = 0
    unresolved = 0
    # Resolve file symlinks first, then directory symlinks if any
    dir_links: list[tuple[str, str]] = []
    for link_rel in symlinks:
        target_rel = resolve_rel_link(symlinks, link_rel)
        if not target_rel:
            unresolved += 1
            continue
        src_path = SYSROOT_DIR / target_rel
        dst_path = SYSROOT_DIR / link_rel
        if src_path.is_file():
            dst_path.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(src_path, dst_path)
            resolved += 1
        elif src_path.is_dir():
            dir_links.append((link_rel, target_rel))
        else:
            unresolved += 1

    for link_rel, target_rel in dir_links:
        src_path = SYSROOT_DIR / target_rel
        dst_path = SYSROOT_DIR / link_rel
        if not dst_path.exists():
            shutil.copytree(src_path, dst_path, dirs_exist_ok=True)
            resolved += 1

    print(f"Resolved {resolved} links ({unresolved} outside-sysroot/unresolved skipped).")

    for p in required:
        if not (p.is_file() and p.stat().st_size > 0):
            raise RuntimeError(f"Missing or empty required sysroot file: {p}")
    print("Sysroot verification passed.")


def main() -> int:
    setup_zig()
    setup_sysroot()
    print("Toolchain setup complete.")
    return 0


if __name__ == "__main__":
    sys.exit(main())

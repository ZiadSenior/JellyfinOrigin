<p align="center">
  <img src="assets/logo.png" width="160" alt="Prism" align="middle">
  &nbsp;&nbsp;&nbsp;&nbsp;
  <img src="docs/platform-lg.svg" height="72" alt="LG webOS" align="middle">
</p>

<h1 align="center">Prism for LG webOS</h1>

<p align="center">A native C11 / SDL2 / OpenGL ES 2.0 Jellyfin client for LG webOS TVs, combining Stremio Origin's smooth TV interface and video pipeline with full native Jellyfin server integration.</p>

<p align="center"><em>Jellyfin is a trademark of the Jellyfin contributors. LG is a trademark of LG Electronics. This project is independent and unofficial.</em></p>

## Screenshots

| Title Details & Cast | Multi-User Profiles |
| :---: | :---: |
| ![Title Details and Cast](docs/screenshots/detail.jpg) | ![Multi-User Profiles](docs/screenshots/profiles.jpg) |

## Features

- **Smooth Native UI:** 60/48 Hz OpenGL ES 2.0 TV interface ported from [stremio-origin/webos](https://github.com/stremio-origin/webos) — zero browser/Chromium overhead, designed for older and newer webOS TVs alike.
- **Jellyfin Authentication:** Connect directly to your Jellyfin server via **Quick Connect** or username & password.
- **Dynamic Libraries & Browse:** Home rows (Continue Watching, Next Up, Latest per library), Discover, Search, and a **Library** tab listing every Jellyfin library you have access to.
- **Multi-User Account Switching:** Sign in and save multiple Jellyfin user accounts on the TV and switch between them (with Jellyfin profile avatars).
- **Direct Play + Automatic HLS Remux Fallback:** Plays original MKV/MP4 codecs directly when supported by the TV, and automatically falls back to lossless **Remux (HLS)** (`DirectStream`) if webOS rejects a high-track-count MKV container — with multi-track **Audio** switching during HLS playback.
- **Watch Paths (Franchise Viewing Orders):** Browse 20 curated film and TV universes (MCU, Star Wars, Middle-earth, Harry Potter, James Bond, Star Trek, X-Men, DCEU, DCAU, and more) with Release, Chronological, and custom routes, Home row integration, and per-season TV progress tracking.
- **Styled ASS & Built-in PGS Subtitles:** Hardware-accelerated `libass` rendering with embedded fonts, native C11 HDMV PGS (`S_HDMV/PGS`) picture subtitle decoding, custom sizing/colors/position/brightness/delay, external + embedded subtitle listing, and in-player **OpenSubtitles** search/download via Jellyfin's Open Subtitles plugin (with multi-language filtering in Settings).
- **Jellyfin SyncPlay:** Create, join, refresh, and leave SyncPlay watch-party groups from the player tray or **Settings → Jellyfin** with synchronized play/pause, seek, queue changes, and readiness handshakes.
- **Lock Controls:** Lock player controls (with bounce-back guard against accidental Home button presses) and hold **OK** to unlock.
- **Live Network Speed:** Real-time `MB/s` download readout above the seek bar (configurable in Settings).
- **IMDb, Critic & TMDB Reviews:** Hold **OK** on any movie, series, or episode for IMDb, Rotten Tomatoes, Metacritic, and TMDB ratings and reviews (add a free TMDB API key via QR code in **Settings → Jellyfin** for written movie/series reviews), plus **Reset Progress** to start over cleanly.
- **In-App Updates:** Automatic release checking against `ZiadSenior/Prism` with Homebrew Channel install support.
- **Trickplay Seek Previews:** Smooth thumbnail strip previews while scrubbing via Jellyfin's `/Videos/{id}/Trickplay` tiles.
- **Media Segments:** Automatic **Skip Intro / Recap / Credits** prompts powered by Jellyfin `/MediaSegments/{id}`.
- **Session & Dashboard Sync:** Accurate `/Sessions/Playing`, pause/resume progress ticks, and immediate `/Sessions/Playing/Stopped` + `/Videos/ActiveEncodings` cleanup on exit or stop.

## Install

### Option 1: Homebrew Channel / Glasshouse Repository (recommended)
Add this repository URL in **Homebrew Channel** or **Glasshouse**:

```text
https://raw.githubusercontent.com/ZiadSenior/Prism/main/apps.json
```

### Option 2: Manual `.ipk` Install
Download the latest `.ipk` from [Releases](https://github.com/ZiadSenior/Prism/releases) and install it onto your LG webOS TV (webOS 3+ ARMv7, tested on webOS 4.4.0) using **webOS Dev Manager**, **Homebrew Channel**, or **Glasshouse**.

## Building from Source (Windows)

Requires Python 3.10+.

```powershell
# 1. Download Zig + webOS ARMv7 buildroot sysroot into .toolchain/
python tools/setup_toolchain.py

# 2. Cross-compile and package dist/tv.prism.app_<version>_arm.ipk
python tools/build_win.py --ipk
```

## Support

If you enjoy Prism and want to support development, you can buy me a coffee on [Ko-fi](https://ko-fi.com/ziadsenior).

## AI Disclosure

The Jellyfin backend integration (REST API, PlaybackInfo/HLS fallback, Trickplay, Media Segments, and WebSocket notifications), Jellyfin-specific UI modifications, Windows cross-compilation scripts, and logo asset replacement in this fork were developed with AI coding assistance on top of the open-source `stremio-origin/webos` codebase, and tested on real LG webOS 4.4.0 hardware.

## License & Attribution

Licensed under the **GNU General Public License v3.0** — see [LICENSE](LICENSE).

- UI, native SDL2/GLES2 engine, `libass` subtitle renderer, and webOS media pipeline derived from [stremio-origin/webos](https://github.com/stremio-origin/webos) (GPLv3).
- Watch Paths schema and 20 franchise JSON packs adapted from [AFinity](https://github.com/MakD/AFinity) (GPLv3) and [jellyfin-doomsday](https://github.com/tjklint/jellyfin-doomsday).
- Jellyfin playback & compatibility behavior inspired by [Litefin](https://github.com/MoazSalem/litefin).

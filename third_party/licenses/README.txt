Third-party code and data in this app and its licences:
- Watch Paths franchise packs (assets/watch_paths/*.json): adapted from MakD/AFinity (GPL-3.0) and tjklint/jellyfin-doomsday.
- libsbdts.so: the optional sound converter and seek-preview H.264 / HEVC picture decoding (tools/dts/sbdts.c) on FFmpeg 7.1.1 (LGPL 2.1 or later, ffmpeg-LGPL-2.1.txt), unmodified, built as described in ffmpeg-SOURCE.txt (tools/build-ffmpeg.sh); a shared library of its own, so it can be rebuilt and replaced.
- SHA-256 and AES (third_party/crypto): Brad Conte's crypto-algorithms, public domain (crypto-algorithms-public-domain.txt).
- P-256 key exchange (third_party/crypto/uecc): micro-ecc by Kenneth MacKay, BSD-2-Clause (micro-ecc-BSD-2-Clause.txt).
- FreeType, HarfBuzz, FriBidi, libass (ISC, 0.17.5), cJSON, stb, qrcodegen, libwebp, SDL2: their licences ship with their sources in third_party/.
- Icons: some drawn from Lucide (ISC, lucide-ISC.txt); the Settings icon is Phosphor Icons' sliders-horizontal, bold (MIT, phosphor-MIT.txt).
The app itself is GPL-3.0.

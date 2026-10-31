# Third-party notices

Ghost Play is Copyright (C) 2026 theghostonline and is distributed under the GNU General
Public License v3.0 or later. It builds on, links or bundles the following components,
each under its own license.

PS5 React, created by half144 and PS5 React contributors.
https://github.com/half144/ps5-react

## Source in this repository

| Component | Where | License |
| --- | --- | --- |
| PS5 media engine and native-app packaging toolkit, from PS5VR, which takes them from an open-source GPL-3.0 PS5 media player (itself a fork of ProsperoPlayer); modified for this project in 2026 | `engine/` | GPL-3.0-or-later |
| Changes to PS5 React | `ps5-react.patch` | GPL-3.0-or-later with the PS5 React attribution term |
| edge264 (H.264 decoder) | `engine/third_party/edge264/` | BSD-3-Clause |
| NanoSVG | `engine/third_party/nanosvg/` | zlib |
| cJSON | `engine/engine/addons/src/cJSON.c` | MIT |
| QR Code generator library, Copyright (c) Project Nayuki | `engine/src/qrcodegen.c`, `qrcodegen.h` | MIT |
| FSR 1 (EASU, RCAS), GLSL port | `engine/engine/shaders/agc/` | MIT (AMD) |
| Anime4K CNN weights | `engine/engine/shaders/agc/` | MIT (bloc97) |
| Inter typeface | `engine/assets/fonts/` | SIL Open Font License 1.1 |
| Roboto typeface | `engine/assets/fonts/` | Apache-2.0 |
| Noto Sans SC, JP, Arabic, Symbols 2, Noto Naskh Arabic, Noto Emoji | `engine/assets/fonts/`, the title's `fonts/` | SIL Open Font License 1.1 |

## Fetched and built with the app

| Component | License |
| --- | --- |
| PS5 React runtime, QuickJS | GPL-3.0-or-later (attribution term above); MIT |
| HarfBuzz | MIT |
| SheenBidi | Apache-2.0 |
| stb_image | MIT / public domain |
| libdvdcss, libdvdread, libdvdnav | GPL-2.0-or-later |
| libudfread, libbluray, libaacs | LGPL-2.1-or-later |
| libgcrypt, libgpg-error | LGPL-2.1-or-later |
| FFmpeg libavformat (dvdvideo, bluray) and libavfilter (bwdif, yadif, transpose), rebuilt | LGPL-2.1+ / GPL as configured |

## Linked libraries (from the PS5 SDK sysroot)

| Component | License |
| --- | --- |
| FFmpeg 7.1 (libavcodec, libavutil, libswresample, libswscale) | LGPL-2.1+ / GPL as configured |
| dav1d | BSD-2-Clause |
| libass, FreeType, FriBidi, Fontconfig, Expat | ISC, FreeType License, LGPL-2.1+, MIT, MIT |
| libsmb2, libnfs | LGPL-2.1-or-later |
| libssh2 | BSD-3-Clause |
| curl | curl License |
| libmicrohttpd | LGPL-2.1-or-later |
| dht (Juliusz Chroboczek) | MIT |
| libiconv | LGPL-2.1-or-later |
| libpng, libjpeg-turbo, libwebp, libxml2 | libpng, IJG / BSD-3-Clause, BSD-3-Clause, MIT |
| OpenSSL | Apache-2.0 |
| zlib, bzip2, xz, zstd | zlib / bzip2 / 0BSD / BSD |

PlayStation and PS5 are trademarks of Sony Interactive Entertainment. This project is not
affiliated with Sony.

# 构建与重新链接 · Building and relinking

Run commands at the root of a clean checkout. Use a path without spaces and set `DEVKITPRO` to the devkitPro installation containing `devkitA64/`, `libnx/` and `tools/`. The public previews were built using devkitA64 r30, libnx 4.12.0 and switch-tools. You also need Bash, Python 3, GNU Make, tar, gzip and xz.

## Build all five applications

Run `make -j4` and then `python3 tools/package.py`. The five NROs are under `SD/switch/`. The individual ZIPs, complete bundle, source archive and checksums are in `dist/`. The optional overlay is a separate, self-contained release asset. See its own README and build script.

## Build a single app

Choose the command for the application you want.

```sh
make -j4 SD/switch/HarborApps/HarborApps.nro
make -j4 SD/switch/HarborGames/HarborGames.nro
make -j4 SD/switch/HarborPerf/HarborPerf.nro
make -j4 SD/switch/HarborMedia/HarborMedia.nro
make -j4 SD/switch/HarborSports/HarborSports.nro
```

HarborApps extracts `third_party/libhaze.tar.gz` into `.build/deps/libhaze/` automatically. The archive includes the modified USB library source and its license. The USB code requires C++20. The linked HarborApps program is distributed under GPL-2.0-only. When distributing modifications, include the corresponding library source, notices and build files.

The first build of HarborMedia or HarborSports runs `tools/build-media.sh`. It checks the [FFmpeg 7.1.6 source](https://ffmpeg.org/releases/ffmpeg-7.1.6.tar.xz) against the recorded SHA-256 digest, extracts it under `.build/deps/`, and builds static libraries without FFmpeg network protocols. The apps provide their own input callbacks.

## Modify FFmpeg and relink

1. Start with a fresh checkout and run `bash tools/build-media.sh` once.
2. Edit `.build/deps/ffmpeg-7.1.6/` as needed. The build script preserves this source directory when it already exists. Keep the original upstream archive intact.
3. Run the following commands. Regenerating the library and removing the generated video object ensures both media applications relink.

```sh
bash tools/build-media.sh
rm -f .build/video.o
make -j4
python3 tools/package.py
```

If redistributing a modified library, include the actual modified library source and corresponding build instructions. The stock packaging script packages the upstream archive, not edits inside the ignored build tree. See [FFmpeg licensing](https://ffmpeg.org/legal.html) and [third-party notices](THIRD_PARTY.txt).

## Artwork and website

The repository includes the application artwork and sample screens. Building NROs does not require macOS. Optional artwork regeneration uses AppKit on macOS via `swift tools/Icons.swift`. The sample renderer in `tools/preview.cpp` uses the same layout code as the apps and a macOS font. It writes PPM files under `.build/` using the module number passed at compile time. Use `-DMODULE=0` for Apps, `1` for Games, `2` for Perf, `3` for Media or `4` for Sports.

Serve the static site locally with `python3 -m http.server 8000 --bind 127.0.0.1 --directory docs`. GitHub Pages can serve `docs/` directly from the main branch.

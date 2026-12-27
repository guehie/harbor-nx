# 构建与重新链接 · Building and relinking

Run commands at the root of a clean checkout. Use a path without spaces and set `DEVKITPRO` to the devkitPro installation containing `devkitA64/`, `libnx/` and `tools/`. The public previews were built using devkitA64 r30, libnx 4.12.0 and switch-tools. You also need Bash, Python 3, GNU Make, tar and xz.

## Build a single app

```sh
make -j4 SD/switch/HarborMedia/HarborMedia.nro
make -j4 SD/switch/HarborSports/HarborSports.nro
```

The first invocation runs `tools/build-media.sh`. It checks the [FFmpeg 7.1.6 source](https://ffmpeg.org/releases/ffmpeg-7.1.6.tar.xz) against the recorded SHA-256 digest, extracts it under `.build/deps/`, and builds static libraries without FFmpeg network protocols. The apps provide their own input callbacks.

## Modify the library and relink

1. Start with a fresh checkout and run `bash tools/build-media.sh` once.
2. Edit `.build/deps/ffmpeg-7.1.6/` as needed. The build script preserves this source directory when it already exists. Keep the original upstream archive intact.
3. Run the following commands. Regenerating the library and removing the generated video object ensures both NROs relink.

```sh
bash tools/build-media.sh
rm -f .build/video.o
make -j4
python3 tools/package.py
```

If redistributing a modified library, include the actual modified library source and corresponding build instructions. The stock packaging script packages the upstream archive, not edits inside the ignored build tree. See [FFmpeg licensing](https://ffmpeg.org/legal.html) and [third-party notices](THIRD_PARTY.txt).

## Artwork and website

The repository includes the application artwork and sample screens. Building NROs does not require macOS. Optional artwork regeneration uses AppKit on macOS via `swift tools/Icons.swift`. The sample renderer in `tools/preview.cpp` uses the same layout code as the apps and a macOS font. It writes PPM files under `.build/` when compiled with `-DMODULE=0` for Media or `-DMODULE=1` for Sports.

Serve the static site locally with `python3 -m http.server 8000 --bind 127.0.0.1 --directory docs`. GitHub Pages can serve `docs/` directly from the main branch.

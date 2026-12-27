# Harbor NX

[中文](README.md) · [Website](https://guehie.github.io/harbor-nx/?lang=en) · [Downloads](https://github.com/guehie/harbor-nx/releases/tag/preview-2) · [Build notes](BUILD.md)

Five independent homebrew applications for the original Nintendo Switch. All five use Simplified Chinese in the app and support controllers and touch input.

[Download all five apps](https://github.com/guehie/harbor-nx/releases/download/preview-2/HarborNX-All-preview-2.zip) · [Source](https://github.com/guehie/harbor-nx/releases/download/preview-2/HarborNX-source.zip) · [SHA-256 checksums](https://github.com/guehie/harbor-nx/releases/download/preview-2/SHA256SUMS.txt)

| [HarborApps 1.2.0](https://github.com/guehie/harbor-nx/releases/download/preview-2/HarborApps-1.2.0.zip) | [HarborGames 1.2.0](https://github.com/guehie/harbor-nx/releases/download/preview-2/HarborGames-1.2.0.zip) | [HarborPerf 1.2.0](https://github.com/guehie/harbor-nx/releases/download/preview-2/HarborPerf-1.2.0.zip) |
| --- | --- | --- |
| ![Software manager](docs/images/screen0.png) | ![Game manager](docs/images/screen1.png) | ![Performance monitor](docs/images/screen2.png) |
| List, update and back up supported NROs. Transfer files by USB or on a trusted LAN. | Browse play history, check mod conflicts and create unencrypted save snapshots. No restore function. | Track temperature, battery and load in the foreground. Export readings to CSV. [Optional in-game overlay](https://github.com/guehie/harbor-nx/releases/download/preview-2/HarborPerfOverlay-1.2.0.zip) requires a compatible loader and ships separately with its source. |

| [HarborMedia 1.3.0](https://github.com/guehie/harbor-nx/releases/download/preview-2/HarborMedia-1.3.0.zip) | [HarborSports 1.0.0](https://github.com/guehie/harbor-nx/releases/download/preview-2/HarborSports-1.0.0.zip) |
| --- | --- |
| ![Music player preview](docs/images/player.png) | ![Match schedule preview](docs/images/fixtures.png) |
| Local music and videos, LAN playback, public Bilibili videos, parts and favorites. | Football and basketball schedules, live room bookmarks, personal playlists and replays. |

**Preview builds.** These screenshots use sample data. Launch, file transfers, save access, sensor readings, playback and input still need verification on real hardware. Haixing rooms often use WebRTC, which depends on the system browser and may fail to play.

## Install

Back up the old NRO when updating. Extract the selected ZIP and copy the desired app folders from `switch/` into the existing `/switch/` directory on the SD card. Keep the old configurations. For DBI MTP use **SD Card → switch**.

Use full application mode for video and web pages. With the default Atmosphère configuration, hold **R** while starting an installed game to reach hbmenu. Open the desired Harbor app. Use **A** to confirm, **B** to return, **L/R** to switch tabs and **−** to see contextual controls. Tap the on-screen controls for the same actions.

Start with the read-only lists and monitor. Keep independent backups before updating software. LAN transfer uses plain HTTP. Some performance readings require sys-clk API 4.

Only use content you are authorized to access. No accounts, media or subscriptions are included. The native player handles supported public single-file MP4 videos. HarborSports also accepts unencrypted, continuous MPEG-TS HLS. Website changes, geographic restrictions and the console browser can affect playback.

## Build and contribute

Set `DEVKITPRO` to the devkitPro root with devkitA64, libnx and switch-tools installed. Use a path without spaces. GNU Make, Bash, Python 3, tar, gzip and xz are also needed.

```sh
make -j4
python3 tools/package.py
```

The build extracts the modified libhaze archive for HarborApps and compiles the included FFmpeg source for HarborMedia and HarborSports. Look for NROs in `SD/switch/` and packaged releases in `dist/`. See [Contributing](CONTRIBUTING.md), [Security](SECURITY.md), [MIT license for original code and artwork](LICENSE) and [Third-party notices](THIRD_PARTY.txt).

The combined HarborApps executable links modified libhaze and is distributed under GPL-2.0-only.

Harbor NX is independent and unaffiliated with Nintendo, Bilibili or Haixing Sports.

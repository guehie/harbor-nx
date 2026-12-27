# Harbor NX

[中文](README.md) · [Website](https://guehie.github.io/harbor-nx/?lang=en) · [Downloads](https://github.com/guehie/harbor-nx/releases/tag/preview-1) · [Build notes](BUILD.md)

Two independent homebrew applications for the original Nintendo Switch. Both use Simplified Chinese in the app and support controllers and touch input.

| [HarborMedia 1.3.0](https://github.com/guehie/harbor-nx/releases/download/preview-1/HarborMedia-1.3.0.zip) | [HarborSports 1.0.0](https://github.com/guehie/harbor-nx/releases/download/preview-1/HarborSports-1.0.0.zip) |
| --- | --- |
| ![Music player preview](docs/images/player.png) | ![Match schedule preview](docs/images/fixtures.png) |
| Local music and videos, LAN playback, public Bilibili videos, parts and favorites. | Football and basketball schedules, live room bookmarks, personal playlists and replays. |

**Preview builds.** Both applications cross-compile. These screenshots use sample data. Launch, networking, playback and input still need verification on real hardware. Haixing rooms often use WebRTC, which depends on the system browser and may fail to play.

## Install

Back up the old NRO when updating. Extract the selected ZIP and copy its app folder from `switch/` into the existing `/switch/` directory on the SD card. Keep the old configurations. For DBI MTP use **SD Card → switch**.

Use full application mode for video and web pages. With the default Atmosphère configuration, hold **R** while starting an installed game to reach hbmenu. Open the desired Harbor app. Use **A** to confirm, **B** to return, **L/R** to switch tabs and **−** to see contextual controls. Tap the on-screen controls for the same actions.

Only use content you are authorized to access. No accounts, media or subscriptions are included. The native player handles supported public single-file MP4 videos. Matchday also accepts unencrypted, continuous MPEG-TS HLS. Website changes, geographic restrictions and the console browser can affect playback.

## Build and contribute

Set `DEVKITPRO` to the devkitPro root with devkitA64, libnx and switch-tools installed. Use a path without spaces. GNU Make, Bash, Python 3, tar and xz are also needed.

```sh
make -j4
python3 tools/package.py
```

The build verifies and compiles the included FFmpeg source archive. Look for NROs in `SD/switch/` and packaged releases in `dist/`. See [Contributing](CONTRIBUTING.md), [Security](SECURITY.md), [MIT license for original code and artwork](LICENSE) and [Third-party notices](THIRD_PARTY.txt).

Harbor NX is independent and unaffiliated with Nintendo, Bilibili or Haixing Sports.

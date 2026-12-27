# 参与海湾开发 · Contributing

欢迎用中文或英文反馈问题、改进文档或提交代码。

Issues and pull requests are welcome in Chinese or English. Describe what changed, what you checked, and whether you ran it on a Switch.

## 反馈问题

先说明应用和版本、启动模式、操作步骤、预期与实际表现。涉及播放时，请区分内置播放器和系统网页。例如「打开直播列表后，点进房间只有声音，网页没有画面」比「直播坏了」更容易定位。

可以用虚构的频道名和示例地址说明问题。涉及隐私或安全缺陷时，请先看 [安全说明](SECURITY.md)。

## 构建与改动

按 [README](README.md) 准备开发环境。可在仓库根目录选择下方对应命令，只编译正在修改的应用。

```sh
make SD/switch/HarborApps/HarborApps.nro
make SD/switch/HarborGames/HarborGames.nro
make SD/switch/HarborPerf/HarborPerf.nro
make SD/switch/HarborMedia/HarborMedia.nro
make SD/switch/HarborSports/HarborSports.nro
```

- 软件管家、游戏管家和性能助手的入口分别在 `src/apps.cpp`、`src/games.cpp`、`src/perf.cpp`。
- 影音中心入口在 `src/media.cpp`，B 站栏目在 `src/bili.cpp`。
- 看球入口在 `src/sports.cpp`，直播间与赛程在 `src/haixing.cpp`。
- 五款应用共用 `src/ui.cpp`。影音中心和看球还共用 `src/player_ui.hpp` 和播放模块。调整按钮时，请让手柄提示和触摸操作保持一致。

## 提交改动

一次 PR 尽量解决一个问题。简述改动原因、受影响的应用，以及对已有配置、备份、收藏或播放记录的影响。修改第三方代码时保留上游来源和许可说明。

写明实际做过的检查。可分别说明编译结果、界面预览和主机运行情况。没有实机时，注明尚未实测即可。截图请遮住个人信息，提交前检查是否意外带入本机配置、媒体文件或构建产物。

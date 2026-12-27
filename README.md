<div align="center">

# 海湾 · Harbor NX

**在 Switch 上管理软件和存档、查看性能、听音乐、看视频和查赛程。**<br>
Five independent homebrew apps for the original Nintendo Switch, with controller and touchscreen support.

[项目主页](https://guehie.github.io/harbor-nx/) · [English](README.en.md) · [预览版下载](https://github.com/guehie/harbor-nx/releases/tag/preview-2) · [使用指南](GUIDE.md) · [参与开发](CONTRIBUTING.md)

[下载五款合集](https://github.com/guehie/harbor-nx/releases/download/preview-2/HarborNX-All-preview-2.zip) · [完整源码](https://github.com/guehie/harbor-nx/releases/download/preview-2/HarborNX-source.zip) · [SHA-256 校验清单](https://github.com/guehie/harbor-nx/releases/download/preview-2/SHA256SUMS.txt)

</div>

| 软件管家 · HarborApps | 游戏管家 · HarborGames | 性能助手 · HarborPerf |
| --- | --- | --- |
| ![软件管家界面](docs/images/screen0.png) | ![游戏管家界面](docs/images/screen1.png) | ![性能助手界面](docs/images/screen2.png) |
| 软件清单、更新、备份和文件传输 | 游玩统计、存档快照和模组冲突检查 | 温度、电量、负载趋势和 CSV 导出 |
| [下载 1.2.0](https://github.com/guehie/harbor-nx/releases/download/preview-2/HarborApps-1.2.0.zip) | [下载 1.2.0](https://github.com/guehie/harbor-nx/releases/download/preview-2/HarborGames-1.2.0.zip) | [下载 1.2.0](https://github.com/guehie/harbor-nx/releases/download/preview-2/HarborPerf-1.2.0.zip) |

| 影音中心 · HarborMedia | 看球 · HarborSports |
| --- | --- |
| ![本地音乐播放，屏幕底部列出播放控制键](docs/images/player.png) | ![比赛列表和查找直播间入口](docs/images/fixtures.png) |
| 本地音视频、局域网串流、B 站选集与收藏 | 足球和篮球赛程、直播间收藏、个人频道与回看 |
| [下载 1.3.0](https://github.com/guehie/harbor-nx/releases/download/preview-2/HarborMedia-1.3.0.zip) · [B 站界面](docs/images/bili.png) | [下载 1.0.0](https://github.com/guehie/harbor-nx/releases/download/preview-2/HarborSports-1.0.0.zip) · [直播界面](docs/images/screen4.png) |

> [!IMPORTANT]
> **预览版，尚未实机验证。** 图片由界面渲染代码和示例数据生成。首次使用建议先浏览软件清单、游戏库和实时监控。更新程序或备份存档前请另存重要数据。海星直播间常用的 WebRTC 依赖系统网页，可能无法播放。

## 安装

1. 从 [Releases](https://github.com/guehie/harbor-nx/releases/tag/preview-2) 下载所需应用的 ZIP。更新时先备份旧 NRO，保留原配置。
2. 解压后将包内 `switch` 下的应用文件夹复制到 SD 卡的 `/switch/`。使用 DBI MTP 时选择 **SD Card → switch**。五款应用均可单独安装，保留 SD 卡中其他文件。
3. 大气层默认配置下，按住 **R** 启动已安装的游戏，进入 hbmenu 后选择相应的「海湾」应用。使用视频和网页功能需要完整应用模式。

方向键或左摇杆选择，**A** 确认，**B** 返回，**L / R** 切栏目，**−** 查看按键。触屏可点按列表、栏目和操作键。

## 三款工具的使用范围

- 软件管家可检查预设仓库的正式版，仅更新符合条件的独立 NRO。局域网传输使用明文 HTTP，请在可信网络中使用。
- 游戏管家以只读方式打开原存档，可创建和校验明文快照。本版不提供恢复写回。
- 性能助手在前台采样，不调频。部分指标需要兼容的 sys-clk 服务，合集不含[可选游戏内浮层](https://github.com/guehie/harbor-nx/releases/download/preview-2/HarborPerfOverlay-1.2.0.zip)。浮层需要已有兼容加载器，另附源码与使用说明。

## 能播放什么

- 影音中心支持本地音乐和视频。B 站页面支持 BV 号、含 BV 的完整链接、公开精选、分 P 和本地收藏。内置播放器仅尝试公开的单段 HTTPS MP4，也可打开 B 站网页播放器。
- 看球可以浏览海星体育的公开赛程和房间列表。自有片源可用 HTTPS MP4、连续未加密的 MPEG-TS HLS 或局域网 HTTP MP4。读取到赛程和房间列表不保证直播能播放。
- 应用界面使用简体中文。网络功能依赖第三方服务和地区授权。项目不提供账号、订阅、节目文件或付费内容访问权限。请只使用有权观看的内容。

## Build

需要 devkitPro 的 devkitA64、libnx、switch-tools，以及 Bash、GNU Make、Python 3、tar、gzip、xz。参考 [devkitPro 工具链安装说明](https://devkitpro.org/wiki/Getting_Started)。本次使用 devkitA64 r30 和 libnx 4.12.0。请将 `DEVKITPRO` 指向工具链根目录，并使用不含空格的构建路径。

```sh
git clone https://github.com/guehie/harbor-nx.git
cd harbor-nx
make -j4
python3 tools/package.py
```

首次构建会校验并编译仓库中的 FFmpeg 7.1.6 源码。构建软件管家时自动解压修改过的 libhaze。每款应用输出到 `SD/switch/` 下的同名目录。打包脚本校验 NRO 元数据和图标，回读 ZIP 后在 `dist/` 生成安装包和 SHA-256 清单。需要修改或重新链接 FFmpeg 时，见 [构建说明](BUILD.md)。

| 目录 | 内容 |
| --- | --- |
| `src/`、`include/` | 应用入口、手柄和触屏界面、文件传输、存档、监控及播放模块 |
| `assets/` | 编入 NRO 的图标和横幅 |
| `third_party/` | 使用的库源码、版本和许可 |
| `tools/` | 依赖构建、打包、图标和预览生成 |
| `docs/` | 不依赖前端框架的中英文 GitHub Pages 站点 |

## 参与与许可

欢迎 [反馈使用问题](https://github.com/guehie/harbor-nx/issues/new/choose) 或 [贡献代码](CONTRIBUTING.md)。请先阅读 [安全与隐私说明](SECURITY.md)，勿公开存档、传输码、私人地址或配置文件。

原创代码与插画采用 [MIT 许可证](LICENSE)。软件管家链接了修改过的 libhaze，组合程序按 GPL-2.0-only 分发。第三方代码及其分发条款见 [THIRD_PARTY.txt](THIRD_PARTY.txt)。本项目由社区独立开发，与任天堂、哔哩哔哩和海星体育无隶属关系。

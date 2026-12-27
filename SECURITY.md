# 安全与隐私 · Security

Please keep sensitive details out of public issues and pull requests. If available, use **Security → Report a vulnerability**. Otherwise, ask for a private reporting channel without describing the vulnerability publicly.

## 报告安全问题

如果仓库的 **Security** 页面提供 **Report a vulnerability**，可通过该入口[私下报告问题](https://docs.github.com/en/code-security/how-tos/report-and-fix-vulnerabilities/report-privately)。如果看不到入口，可在公开 Issue 中仅询问维护者如何私下联系，等渠道确认后再提供细节。

私下报告时，说明受影响的应用、版本、使用场景和影响范围。请用虚构数据说明现象，避免传递凭据、个人媒体和未脱敏的配置文件。

## 公开反馈前

- 软件管家的局域网传输使用明文 HTTP。请勿公开临时码、传输地址、程序备份或 `/Transfer` 中的个人文件。
- 游戏管家在 `/HarborGames/backups/` 保存明文快照。请勿上传存档、玩家信息或完整备份清单。
- 性能助手的 `/config/HarborPerf/logs/` 会保存手动导出的 CSV。排查问题时仅摘录相关指标。
- 影音中心的 `/config/HarborMedia/` 可能包含播放历史、本地路径、局域网地址和 B 站收藏。
- 看球的 `/config/HarborSports/library.tsv` 以明文保存手动频道地址和收藏。导入的 `channels.m3u`、`schedule.tsv` 也可能包含私人链接。
- 分享截图或日志前，遮住账号、设备标识、内网地址、完整播放链接及临时访问参数。示例地址可用 `https://example.org/video.mp4`。

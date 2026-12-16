# 正式程序集成、版本与回归

Status: ready-for-agent
Blocked by: 01, 02, 03

合并后检查正式入口、当前会话、关窗下载、缺片处理和入库。版本号更新至 0.4.0。MSVC 构建并跑完整 CTest，使用独立输出目录校验 Windows 包，保留旧版本发布物。记录环境、实测和未覆盖场景。

## 正式程序隔离验收（2026-12-16）

Windows、MSVC 19.44、Qt 6.8.3、WebView2 SDK 1.0.3537.50 与系统 Runtime。使用真实 Main、WebVideoWindow、AppSession、yt-dlp、FFmpeg 和媒体库。仅在独立测试构建的 main.cpp 设置独立 INI 与空库，用定时器经 QML 入口驱动窗口，未使用剪贴板、原库或发布目录。脚本和样片不进入正式程序。

复跑步骤（本机集成目录可用 `scripts\devenv.bat python build/v04-accept.py`，本地验收辅助文件不入库）：

1. 在回环地址随机端口提供阶段 B 样片，页面下发 HttpOnly Cookie，定时 fetch 带测试签名的多档 0.m3u8、1.mp4、损坏清单（v360.m3u8 的中间分片改成恒返 404）。媒体请求缺 Cookie 返回 403。
2. 全局并发 1，Smart Mode 开启。调用 Main.showWeb，观察三个候选初始均未选中，主清单列出 360p 和 180p。展开其他资源，经 change 改名、全选，batch 后 500 ms 关闭嗅探窗，返回 true。
3. 实测主列表从三条排队变成两条入库、一条失败。服务端收到带 Cookie 的请求，缺片请求共 6 次。库中只有 Ocean、City 各一份 MP4 和 JSON，ffprobe 确认两份视频均为 640×360、6 秒、含音频。JSON 保存页面地址，不含媒体地址、测试签名和 Cookie。缺片任务显示通用内容不可用提示，可重新获取或重试。

该轮覆盖正式窗口到主列表与产物，未模拟鼠标点击菜单，未验证第三方站点、代理认证、缺失 Runtime、分离音轨与刷新后的断点恢复。阶段 A/B 原型结果单独记录。

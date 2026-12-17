<div align="center">

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/design/brand/octograb-icon-dark.png">
  <img src="docs/design/brand/octograb-icon-light.png" width="76" height="76" alt="OctoGrab">
</picture>

<h1>OctoGrab</h1>

兼容多个上游后端的 Windows 桌面视频聚合下载工具。<br>
只做客户端适配、不修改任何上游源码，把多个下载器接到同一个界面和媒体库里。

[工作流程](#它是怎么工作的) · [界面一览](#界面一览) · [后端支持](#后端支持) · [快捷键](#快捷键) · [从源码构建](#从源码构建) · [常见问题](#常见问题)

![Platform](https://img.shields.io/badge/platform-Windows%2010%2F11-0078D4?style=flat)
![Qt](https://img.shields.io/badge/Qt-6.8%20LTS-41CD52?style=flat)
![C++](https://img.shields.io/badge/C%2B%2B-20-00599C?style=flat)

<br>

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/screenshots/main-dark.png">
  <img src="docs/screenshots/main-light.png" width="780" alt="OctoGrab 主窗口">
</picture>

主窗口顶部一条工具栏管完常用操作：左侧「粘贴链接」直接读剪贴板并识别分享口令，紧跟 Smart Mode 开关、类型 / 档位 / 格式与保存位置预设，右侧常驻微信视频号代理芯片与设置入口；下方通栏列出本地媒体库与正在下载的任务。

</div>

---

不同的视频站往往得换不同的下载器：`yt-dlp` 覆盖面广，`douyin-downloader` 和 `wx_channels_download` 各管一摊，`dtk` 跑在自托管服务上。它们各自一套命令行参数、输出目录和登录方式，下完的文件也散在各处。OctoGrab 把这几条路径收进同一个 Windows 桌面客户端里，按链接自动分派，下载后统一归档。

## 它是怎么工作的

**网页视频嗅探**（v0.4）。点击主窗口右上角的侧栏按钮，在展开的面板中输入网址或点击「粘贴链接并前往」。播放有权下载的视频，从右侧列表选择 HLS（M3U8）或 MP4 点播资源。窄窗下用「视频资源」和「返回网页」切换。「粘贴链接」菜单和解析失败提示也可打开面板。

可跨页勾选、改名和临时调整参数。即使开启 Smart Mode，也要手动确认候选。再次点击侧栏按钮可收起面板，保留网页和勾选。「结束会话」会关闭网页、清空候选，已入队的任务仍在主列表继续。直接粘贴 M3U8 仍走普通流程。

网页使用系统 Microsoft Edge WebView2 Evergreen Runtime。缺失时仍可常规下载。需要登录时在内置网页中操作，登录态仅限当前会话。暂不支持直播录制和受保护内容。

1. **粘贴提取**：点击「粘贴链接」（或按 `Ctrl + V`）读取剪贴板，从分享口令文案里提取第一条 `http(s)` 链接。
2. **平台路由**：按域名分派给对应后端（YouTube、X 等走 `yt-dlp`，抖音默认走 `douyin-downloader` 或自托管 `dtk`，微信视频号通过本地代理捕获），需要时可在条目的「出处」格手动覆盖。
3. **排队或挑选**：Smart Mode 开启时，单条和合集去重后直接按工具条预设入队；关闭则打开独立非模态「解析窗」，可以逐条勾选、过滤、挑档位和外挂字幕。`yt-dlp` 任务支持行内暂停、断点续传与取消。
4. **后处理与入库**：按需要调用 `ffmpeg` 合并音视频流、转封装（MP4 / MKV）、转码（H.264 / H.265 / MP3 / M4A / OGG）或嵌入字幕，补齐封面或首帧缩略图后写进库目录。

## 界面一览

<table>
<tr>
<td width="50%" valign="top">
<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/screenshots/settings-general-dark.png">
  <img src="docs/screenshots/settings-general-light.png" alt="常规设置与路由默认表">
</picture><br>
<b>常规设置与路由表</b><br>
切换跟随系统 / 浅色 / 深色双主题，管理库目录、导出或导入 JSON 下载清单，并为不同平台指定默认后端。
</td>
<td width="50%" valign="top">
<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/screenshots/settings-ytdlp-dark.png">
  <img src="docs/screenshots/settings-ytdlp-light.png" alt="后端状态卡与字幕设置">
</picture><br>
<b>托管后端与字幕预设</b><br>
自动检测并更新 <code>yt-dlp</code> 与 <code>ffmpeg</code>（支持手动覆盖路径），也可配置 Smart Mode 的字幕预设与容器内嵌开关。
</td>
</tr>
</table>

> 除上述页面外，独立「连接」设置页提供应用于 `yt-dlp` 的 HTTP / HTTPS / SOCKS5 代理配置与连通测试、全局同时下载数（1–8，默认 3）以及每任务限速。

## 后端支持

| 后端 | 定位与覆盖范围 | 供给方式 | 说明与边界 |
|---|---|---|---|
| `yt-dlp` | 通用后端（YouTube、X 等大量站点） | 首次运行确认后从 GitHub Release 自动拉取（支持镜像回退），也可手动指定可执行文件 | 支持解析、多档位、格式转换、外挂/嵌入字幕、代理、限速及暂停/恢复/取消 |
| `douyin-downloader` | 抖音默认专用后端 | 用户自备目录，在设置中指定或通过 `OCTOGRAB_DOUYIN` 环境变量提供 | 上游 CLI 无纯元数据模式，走「直投」路线（作者主页走浏览器兜底，单条链接目前受平台拦截）；不支持自动回退与暂停/取消 |
| `wx_channels_download` | 微信视频号专用后端 | 自动拉取管理 | 通过启动本地抓包代理（需 UAC 提权装证书）配合微信客户端播放触发下载，工具条常驻代理状态芯片；不支持暂停/取消 |
| `dtk` | 抖音可选专用后端 | 用户自托管服务（设置里填写服务地址与 API Key） | 支持真解析（单条元数据 / 主页翻批）与服务端下载取回；不支持自选档位与暂停/取消 |
| `ffmpeg` | 合并与后处理依赖 | 随托管机制从 `GyanD/codexffmpeg`（essentials）自动拉取 | 负责多流合并、容器转换、编码转换、字幕嵌入以及媒体库首帧抽帧 |

## 快捷键

| 快捷键 | 作用域 | 作用 |
|---|---|---|
| `Ctrl + V` | 主窗口（搜索框未聚焦时） | 读取剪贴板链接并开始解析 |
| `Ctrl + F` | 主窗口 / 解析窗 | 聚焦搜索框并全选 |
| `Ctrl + ,` | 主窗口 / 设置窗口 | 打开或隐藏设置窗口 |

## 从源码构建

### 环境要求

- **操作系统**：Windows 10 / 11（x64；Windows 10 需确认已安装 `Segoe Fluent Icons` 字体）
- **工具链**：Visual Studio 2022（C++20 / MSVC 工具集）、CMake ≥ 3.22、Ninja
- **依赖**：Qt 6.8.3（`msvc2022_64`，含 Core / Quick / QuickControls2 / QuickTest / Test）
- CMake 配置时从 NuGet 获取 Microsoft.Web.WebView2 1.0.3537.50 并校验 SHA-256。离线配置可在下方配置命令末尾加 `-DOCTOGRAB_WEBVIEW2_PACKAGE=D:/sdk/microsoft.web.webview2.1.0.3537.50.nupkg`，路径替换为本地同版本包。

### 构建、测试与打包

所有命令建议通过 `scripts\devenv.bat` 执行，它会自动配置 MSVC、Qt 6.8、CMake 和 Ninja 的环境变量（默认查找 `C:\Qt\6.8.3\msvc2022_64` 与 Visual Studio 2022 Community，可通过 `OCTOGRAB_QTDIR` / `OCTOGRAB_VSPATH` 覆盖）。

```bat
:: 1. 配置（首次或修改 CMakeLists.txt 后）
scripts\devenv.bat cmake --preset msvc-ninja

:: 2. 编译
scripts\devenv.bat cmake --build --preset msvc-ninja

:: 3. 运行全量测试（不依赖外网与真实上游后端）
scripts\devenv.bat ctest --preset msvc-ninja

:: 4. 启动程序
scripts\devenv.bat build\msvc-ninja\octograb.exe
```

打包独立分发的目录与压缩包：

```bat
scripts\devenv.bat scripts\package.bat
```

打包产物输出到 `out\OctoGrab-win64\` 与 `out\OctoGrab-win64.zip`，内置 Qt 运行时与 app-local MSVC 运行库，解压即可在干净的 Windows 机器上直接运行。

> 从 Git Bash 调用时，请写作 `cmd //c "scripts\\devenv.bat <命令>"`。

## 常见问题

<details>
<summary>Windows 10 启动时提示缺少字体怎么处理？</summary>

界面单色图标统一使用系统图标字体 `Segoe Fluent Icons`，启动时会检查必需字体族是否齐全，缺失会直接报错而不是静默回退成方框。Windows 11 已内置该字体；Windows 10 需要手动安装微软官方提供的 `Segoe Fluent Icons` 字体后重新启动。

</details>

<details>
<summary>抖音链接为什么不进解析窗？douyin-downloader 和 dtk 怎么选？</summary>

`douyin-downloader` 上游 CLI 没有「只获取元数据不下载」的模式，因此路由到它时走「直投」路线——跳过解析直接交给后端执行，目前单条视频链接受平台门禁拦截，作者主页链接走上游的浏览器兜底。如果你自己部署了 `dtk` HTTP 服务，可以在「设置 → 常规 → 路由默认表」把抖音默认后端切到 `dtk`，即可恢复真解析与单条/主页批量挑选。

</details>

<details>
<summary>微信视频号为什么需要管理员权限？怎么使用？</summary>

`wx_channels_download` 通过本地抓包代理拦截视频号媒体流，首次启用需要向系统安装根证书并切换系统代理，因此会弹出一次 Windows UAC 提权确认。代理启动后，在微信桌面端里播放并暂停目标视频号内容，注入的下载按钮出现后即可自动入库。

</details>

<details>
<summary>为什么只有 yt-dlp 任务支持暂停、恢复和取消？</summary>

常规 `yt-dlp` 任务通过保留 `.part` 临时文件和 `--continue` 尝试断点续传。网页嗅探和直接粘贴的 M3U8 任务暂停后恢复时会从头下载，避免相同地址的内容发生变化后拼错分片。网页视频地址过期时，可在失败行点击「重新获取视频」，回到来源页重新播放并确认。其他三个后端不支持单条暂停和取消，界面会禁用相关按钮并给出提示。

</details>

<details>
<summary>会支持 macOS 或 Linux 吗？</summary>

目前仅面向 Windows（x64）。界面字体族、图标字体与部分后端封装（如微信代理系统设置与 Windows 可执行文件供给）均按 Windows 环境实现。

</details>

## 项目文档

- [产品路线图](ROADMAP.md) — v0.5 至 v1.0 的版本目标、优先级与验收场景
- [领域词汇表](GLOSSARY.md) — 后端、适配器、路由、直投、解析窗等核心概念的准确定义
- [界面契约](docs/design/ui.md) — 色彩 token、字体、间距、动效与组件边界约定
- [架构决策记录](docs/adr/) — 技术选型与关键设计取舍（ADR-0001 ~ ADR-0015）
- [开发协作约定](AGENTS.md) — 当前版本状态、环境细节与仓库规则

<div align="center">

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/design/brand/octograb-icon-dark.png">
  <img src="docs/design/brand/octograb-icon-light.png" width="76" height="76" alt="OctoGrab">
</picture>

<h1>OctoGrab</h1>

兼容多个上游后端的 Windows 桌面视频聚合下载工具。<br>
只做客户端适配、不修改任何上游源码，把多个下载器接到同一个界面和媒体库里。

**[下载 Windows 64 位便携版](https://github.com/agudeloshanta7-ai/OctoGrab/releases/latest/download/OctoGrab-win64.zip)** · [发行说明](https://github.com/agudeloshanta7-ai/OctoGrab/releases/latest) · 完整解压后运行 `octograb.exe`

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

**网页视频嗅探**。点击主窗口右上角的侧栏按钮，在展开的面板中输入网址或点击「粘贴链接并前往」。播放有权下载的视频，从右侧列表选择 HLS（M3U8）或 MP4 点播资源。窄窗下用「视频资源」和「返回网页」切换。「粘贴链接」菜单和解析失败提示也可打开面板。

**批量选集（v0.7）**

1. 在网页上展开剧集列表，点「选集」，选定一季或一路，输入范围并取消勾选不需要的集。网页加载更多后点「重新识别」，再核对新增集。只识别已显示且能区分集号的链接或按钮，无法识别时可回「资源」手选。
2. 点「获取所选」。收起侧栏后仍会继续，遇到「待接管」时展开，在网页上切到目标集或播放正片，再点「继续」。如果已找到视频但网页缺少集号信息，等待超时后可点「留待核对」，先获取后续集，再手动选择正片。独立链接和同页按钮需分开获取。
3. 在「核对」中预览画面、改选正片、改名或选择音轨。预览只取有限样本，部分 MP4 和 HLS（如 fMP4 分片）无法预览，可回网页确认。点击「加入 N 集」才会提交。可先提交已确认的集，再对失败项点「补取本集」。

有可靠剧季或单集标识时，同一集改名、换画质或更换临时地址仍只保留一份。已有任务请回原任务处理。剧名和合集标识可靠时，成品进入「播放列表」并保留原集号。退出后仅恢复已提交的任务。

可跨页勾选、改名和临时调整参数。即使开启 Smart Mode，也要手动确认候选。再次点击侧栏按钮可收起面板，保留网页和勾选。「结束会话」会关闭网页、清空候选，已入队的任务仍在主列表继续。直接粘贴 M3U8 仍走普通流程。

网页使用系统 Microsoft Edge WebView2 Evergreen Runtime。缺失时仍可常规下载。需要登录时在内置网页中操作，登录态仅限当前会话。暂不支持直播录制和受保护内容。

1. **粘贴提取**。点击「粘贴链接」或按 `Ctrl + V`，从分享文案中提取多条 HTTP(S) 链接。同一批次中相同链接只解析一次。
2. **平台路由**：按域名分派给对应后端（YouTube、X 等走 `yt-dlp`，抖音默认走 `douyin-downloader` 或自托管 `dtk`，微信视频号通过本地代理捕获），需要时可在条目的「出处」格手动覆盖。
3. **排队或挑选**。没有待选批次时，智能模式会按预设直接提交单条链接（含合集）。多条链接始终先预览，确认后再入队。关闭智能模式可在解析窗调整档位、格式和字幕。
4. **后处理与入库**：按需要调用 `ffmpeg` 合并音视频流、转封装（MP4 / MKV）、转码（H.264 / H.265 / MP3 / M4A / OGG）或嵌入字幕，补齐封面或首帧缩略图后写进库目录。

### 下载队列（v0.5）

**分批提交**。在主窗口或解析窗继续粘贴即可追加来源。按来源整组勾选或逐条挑选，解析失败的组可单独重试。「下载所选」只提交当时已解析且选中的条目，包含被搜索隐藏的选择。稍后返回的结果仍等你确认。关闭解析窗会保留待选内容，清空或退出程序后不再保留。抖音直投按任务计数，实际视频数可能更多。

**调整顺序和批量操作**。入队后仍停留在当前分类。打开「全部」旁的「下载队列」，可折叠分区、筛选状态、拖动等待任务，或用行尾菜单移到最前或最后、查看参数和复制脱敏错误。勾选多项后可批量暂停、恢复、重试、取消或移除失败项。搜索、筛选或折叠分区会取消隐藏项的勾选。未勾选时，「全部暂停」「全部继续」和「重试全部失败项」作用于整个队列。取消可能丢失临时进度，请先核对确认框中的范围。

**失败与空间不足**。短暂网络故障最多自动重试 3 次，依次等待 10、30、90 秒，等待时可立即重试或取消。登录或地址失效时按行内提示处理。预览只估算已知大小，转换还需要临时空间。空间不足时停止派发新任务，腾出空间后点击「重新检查并继续」。

**关闭和重启**。有任务正在执行或等待时，可转入系统托盘继续处理，或保存队列并退出。右键托盘图标可暂停或继续全部任务、打开主窗口或明确退出。队列处理完毕后点击汇总通知可查看结果。在「设置 → 常规 → 下载队列」中可更改关闭行为、关闭通知或开启启动时自动继续。

重启默认等待确认。点击「继续下载」会沿用入队时的参数，主动暂停、失败或需核对的任务留待手动处理。转换中断可从完整原件重新开始，入库中断会核对成品和库记录。切换库目录前请留意未完成任务的保存位置。导出的下载清单只包含媒体库条目，不能用来恢复队列。

| 来源 | 重启后如何继续 |
| --- | --- |
| 常规 `yt-dlp` | 尝试复用临时进度，能否续传取决于来源 |
| 网页嗅探、直贴 M3U8 | 网页任务需重新播放并确认候选。直贴地址无法安全保存时需重新提供。两者均从头下载 |
| 抖音直投 | 核对已下载内容后手动确认，避免重复执行整批 |
| `dtk` | 先查询原服务端任务，状态不明时先核对，避免重复提交 |
| 微信视频号 | 先检查已补扫的完整产物，必要时重新触发 |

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
| `douyin-downloader` | 抖音默认专用后端 | 用户自备目录，在设置中指定或通过 `OCTOGRAB_DOUYIN` 环境变量提供 | 支持单条视频直投和作者主页批量下载。请保持登录状态有效，下载主页作品时可能需要浏览器验证。不自动回退，启动后不支持暂停或取消 |
| `wx_channels_download` | 微信视频号专用后端 | 自动拉取管理 | 通过启动本地抓包代理（需 UAC 提权装证书）配合微信客户端播放触发下载，工具条常驻代理状态芯片；启动后不支持暂停或取消 |
| `dtk` | 抖音可选专用后端 | 用户自托管服务（设置里填写服务地址与 API Key） | 支持真解析（单条元数据 / 主页翻批）与服务端下载取回；不支持自选档位，启动后不支持暂停或取消 |
| `ffmpeg` | 合并与后处理依赖 | 随托管机制从 `GyanD/codexffmpeg`（essentials）自动拉取 | 负责多流合并、容器转换、编码转换、字幕嵌入以及媒体库首帧抽帧 |

## 快捷键

| 快捷键 | 作用域 | 作用 |
|---|---|---|
| `Ctrl + V` | 主窗口 / 解析窗（编辑框外） | 解析剪贴板中的链接，已有待选批次时追加来源 |
| `Ctrl + F` | 主窗口 / 解析窗 | 聚焦搜索框并全选 |
| `Ctrl + A` | 下载队列（编辑框外） | 全选当前展开分区内的筛选结果 |
| `Shift` + 点击复选框 | 下载队列 | 在当前展开的筛选结果中连选 |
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
<summary>抖音直投为什么不显示视频数？douyin-downloader 和 dtk 怎么选？</summary>

OctoGrab 将链接直接交给 `douyin-downloader` 下载，入队前不预取作品列表。因此多链接预览按直投任务计数，一个作者主页任务可能下载多条视频。要在下载前挑选作品，可部署 `dtk` HTTP 服务，在「设置 → 常规 → 路由默认表」把抖音默认后端切到 `dtk`。

单条视频建议使用新版 `douyin-downloader`，并在「设置 → 抖音」确认登录状态。若未返回作品详情，请先确认作品可见且允许下载。若同时提示登录问题，请点击「登录 / 刷新 cookie」后重试。

</details>

<details>
<summary>微信视频号为什么需要管理员权限？怎么使用？</summary>

`wx_channels_download` 通过本地抓包代理拦截视频号媒体流，首次启用需要向系统安装根证书并切换系统代理，因此会弹出一次 Windows UAC 提权确认。代理启动后，在微信桌面端里播放并暂停目标视频号内容，注入的下载按钮出现后即可自动入库。

</details>

<details>
<summary>哪些任务可以暂停、恢复或取消？</summary>

尚未派发的任务都可以暂停和取消。开始执行后，常规 `yt-dlp` 任务通过保留 `.part` 临时文件和 `--continue` 尝试断点续传。网页嗅探和直接粘贴的 M3U8 任务恢复时会从头下载，避免拼错分片。网页视频地址过期时，可在失败行点击「重新获取视频」。其他后端按能力提供操作，批量操作会说明跳过原因。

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

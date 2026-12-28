# OctoGrab

兼容多个上游后端的视频聚合下载工具：只适配、不修改上游，把 yt-dlp、douyin-downloader、wx_channels_download、dtk 统一到同一个桌面界面与媒体库。

## 现状

- **v0.1 已全部收口**：票 01–11、13–23 done，12 置 `wontfix`；09（Windows 打包）实机人工验收通过，发布包单目录解压即运行（含 Qt 与 app-local MSVC 运行时）。
- **v0.2 已收口**：票 01（粘贴入口一键按钮）、02（设置改独立分类窗口）done。
- **v0.3 已收口**（对齐 4K Video Downloader+ 的 UI 与功能面）：票 01–09 全部 done——列表信息、内联工具条、Smart Mode、解析窗质量选择、字幕、音频格式、导出/导入、连接设置（代理/并发/限速）、行内暂停/恢复/取消。总计划与定案住 `.scratch/v0.3/plan.md`。
- **v0.4 已收口**，票 01–04 已完成。网页视频嗅探已集成到主窗口右侧栏，支持 HLS / MP4 点播、跨页选择、主队列下载与重新获取。Windows 包通过本机与全新 Windows 沙盒验收，范围见 `.scratch/v0.4/issues/04-integration.md`。
- **v0.5 已收口**，票 01–14 已完成。支持多链接分组预览、下载队列批量管理、重启恢复、有限重试、磁盘空间检查、托盘与汇总通知。[Windows 便携包](https://github.com/agudeloshanta7-ai/OctoGrab/releases/tag/v0.5)的验收范围见 `.scratch/v0.5/issues/14-integration.md`。
- **v0.6 已收口**，票 01–08 已完成。命名模板（预设+自定义）与五规则分目录、入库时生效只影响新下载、归档设置页实时预览、合集实体行+详情两级与列表/封面网格切换、库递归重建与老库标题兜底分组。[Windows 便携包](https://github.com/agudeloshanta7-ai/OctoGrab/releases/tag/v0.6)的验收范围见 `.scratch/v0.6/issues/08-integration.md`（全新系统沙盒复验留待后续）。
- **v0.7 已收口**，票 01–11 已完成。网页嗅探支持候选预览、选集、逐集获取、集中核对与补取、单集去重及播放列表归档。[Windows 便携包](https://github.com/agudeloshanta7-ai/OctoGrab/releases/tag/v0.7)的受控页面验收见 `.scratch/v0.7/issues/11-integration.md`（未验证外站）。
- 待办：订阅属 P3，待独立 grilling（见 `.scratch/v0.3/plan.md`「P3 与不做」）。

技术栈：Qt 6.8 LTS + MSVC（VS 2022 工具集）+ CMake/Ninja + C++20，CTest 接入 Qt Test，应用服务层主接缝与适配器注入点可测。

逐票的形状、测试、验收与如实记，见各票面落地记（`.scratch/<版本>/issues/`）与 git 提交信息，**不回写本文件**——现状只保留版本级摘要，新票收口时更新上面几行即可。不要在此添加目录树或代码风格段落。领域词汇见 `GLOSSARY.md`，已敲定的决策见 `docs/adr/`，工程约定见 `docs/agents/`，界面契约（颜色/字体/密度/组件归属）见 `docs/design/ui.md`。

## 命令

所有命令都要在 `scripts\devenv.bat` 提供的环境里跑 —— 它负责 MSVC 工具链、Qt 6.8 与 CMake/Ninja 的 PATH 以及 `CMAKE_PREFIX_PATH`。从 Git Bash 调用写作 `cmd //c "scripts\\devenv.bat <命令>"`。

- 配置（首次、或改了 CMakeLists 之后）：`scripts\devenv.bat cmake --preset msvc-ninja`
- 构建：`scripts\devenv.bat cmake --build --preset msvc-ninja`
- 全部测试：`scripts\devenv.bat ctest --preset msvc-ninja`
- 单个测试（看逐条断言输出）：`scripts\devenv.bat ctest --test-dir build/msvc-ninja -R tst_applicationservice -V`
- 运行 GUI：`build\msvc-ninja\octograb.exe`（同样要在 devenv 环境里，Qt DLL 才在 PATH 上）
- 打包发布：`scripts\devenv.bat scripts\package.bat` → `out\OctoGrab-win64\`（单目录，含 Qt 运行时与 app-local MSVC 运行库，解压即运行）与同名 zip。发布包本身不依赖 devenv / Qt / Python。
- VS 2022 里 F5 调 GUI：直接打开本文件夹，配置选 `msvc-ninja`、启动项选 octograb。前提是机器级
  环境已备：系统变量 `CMAKE_PREFIX_PATH` 与系统 PATH 里的 Qt bin（不走 devenv 的入口靠它们）。
  若调试目标列表空白或报 `LNK1104 kernel32.lib`：是 VsDevCmd 崩了、LIB 没注入进去，先查系统
  PATH 里的裸引号（NVIDIA PhysX 遗留项干过这事；`devenv.bat` 里的 `set PATH=%PATH:"=%` 只兜
  命令行的底，兜不到 VS 内部）。VS 断点只覆盖 C++，QML 靠日志与测试。
- 交互式 shell：`scripts\devenv.bat` 不带参数

WebView2 SDK 由 CMake 从 NuGet 获取并校验，离线包参数见 README。Qt 依赖是 Qt 6.8.3 的 `msvc2022_64`（Qt Online Installer 安装），靠 `CMAKE_PREFIX_PATH` 定位。`devenv.bat` 默认 `C:\Qt\6.8.3\msvc2022_64` 与 Visual Studio 2022 Community，可用 `OCTOGRAB_QTDIR` / `OCTOGRAB_VSPATH` 覆盖。

lint、格式化、静态分析均未配置。

## 硬性约束

- 未经用户确认不得推送、不得强推、不得删除分支。
- 不静默重构；改动范围限于当前票。
- 不新增或升级依赖，除非票里明确要求。

新规则只在 agent 重复犯同一个错之后追加，不预先编造。

## Agent skills

### Issue tracker

Issue 与 spec 以 markdown 文件形式存放在本仓库的 `.scratch/<feature>/` 下。见 `docs/agents/issue-tracker.md`。

### Triage labels

沿用五个经典角色，标签字符串不变（`needs-triage`、`needs-info`、`ready-for-agent`、`ready-for-human`、`wontfix`），另有闭合态 `done` 表示票已落地收口。见 `docs/agents/triage-labels.md`。

### Domain docs

单上下文：仓库根目录一个 `GLOSSARY.md` 加 `docs/adr/`。见 `docs/agents/domain.md`。

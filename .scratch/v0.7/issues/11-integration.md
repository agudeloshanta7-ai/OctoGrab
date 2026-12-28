# 11 · 网页嗅探增强集成验收与 Windows 便携包

Status: done
Blocked by: 05, 10

本地产品规格 `../spec.md` · 用户故事 1–20 · 验收 A–M 见下表

## 交付行为

在真实桌面程序和 Windows 便携包中验证从网页选集、获取、核对、提交到播放列表归档的完整体验。交付可复查的验收记录和本地便携包，不含对外发布。

## 验收条件

- [x] 全量回归测试通过。使用隔离配置、队列、媒体库和合成媒体。构建产物与原发布包分开，测试页面、原型和辅助脚本不进入发布目录。
- [x] 独立链接与地址完全不变的同页页面各自运行主验收。确认前无新增任务，确认后逐项核对 1、2、4、5、6、7、8、9、10 的正片画面、标题、任务、成品和原集号。预告、广告、分离音轨和清晰度变体不另计。
- [x] 两类页面都验证收起继续、接管恢复、停止、超时、先交 8 集再补 1 集。覆盖加载更多、按钮重排、预取、迟到事件、集中改选和无法识别时手选。
- [x] 核对两种协议的实际预览、取消清理、同集去重、切换签名、重启换源、暂停意图、归档与重建。检查假凭据未进入日志、队列、媒体库和发布物。
- [x] 覆盖宽窄窗、双主题、全屏、退出确认、运行时缺失、普通粘贴、直贴 M3U8 和跨页手选。核对便携包脱离开发环境启动并复跑两类主路径。
- [x] 逐项记录 A–M 的环境、实际结果和证据，明确未通过或未覆盖的场景。受控页面和外部站点分开报告，不以模拟后端结果声称真实站点兼容。更新使用说明和版本级记录，不推送、不上传发布包。

## Comments

### 2026-12-28 · 本机验收

Windows 11 x64，Qt 6.8.3，MSVC 19.44，RelWithDebInfo，系统 WebView2。基线 `de4a0b6`，本票将 CMake 项目版本改为 0.7.0。仅在本机回环地址运行合成点播页面，未登录、未测试第三方站点，未发布。

- **桌面实跑**。开发目录和 ZIP 解压目录各启动实际 `octograb.exe`。包外 Qt 测试插件通过独立组织名、INI、临时目录和空库隔离每轮，驱动主窗 QML。复用本机已安装的托管 yt-dlp、FFmpeg、ffprobe，实际派发、下载、入库。解压版 PATH 只留 Windows 与 System32，清除 Qt SDK 和 QML 导入变量，另指定仅含测试插件的搜索路径。没有在全新系统或无插件条件下验证首启。
- **复核方法**。用 [fixture.py](../episode-probe/fixture.py) 生成 10 秒正片。沿用 [acquisition.py](../../../tests/web/acquisition.py) 的剧季、单集属性，在首页识别 10 集，全选后去掉 3，点「获取所选」，第 2 集收起，完成后展开提交。记录页面选择、提交顺序和已加入状态。按每份 JSON 的 fileName 读取成品，用 [picture](../episode-probe/check.py) 解码首帧上沿八格，与 MARKS 比较。核对标题「海边的一天 第 N 集」、10 秒时长、不同 contentId、同一 playlist ID、剧名及原 index。每轮均为独立空库。
- **回归**。仓库根目录下经 `scripts\devenv.bat` 执行 `ctest --preset msvc-ninja`，21/21 通过，165.57 秒。另跑 `python tests/web/preview.py` 通过。运行 `python tests/web/acquisition.py`，前 10 组通过，linked-review 与其他窗口并发时失焦。单独运行 `python tests/web/acquisition.py linked-review linked-submit` 两组通过，未放宽断言。此脚本以真实 WebView2 验证页面动作，下载接口为替身。

| 原集号 | 1 | 2 | 4 | 5 | 6 | 7 | 8 | 9 | 10 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| 正片 | MP4 | HLS | MP4 | HLS | MP4 | HLS | HLS | MP4 | HLS |
| 预期标记（十六进制） | A6 | 37 | 49 | DC | 63 | 92 | E1 | 5A | 8D |
| 开发版链接 / 同页（各一轮） | A6 | 37 | 49 | DC | 63 | 92 | E1 | 5A | 8D |
| 解压版链接 / 同页（各一轮） | A6 | 37 | 49 | DC | 63 | 92 | E1 | 5A | 8D |

### A–M 结果

| 项 | 核对结果与证据 |
| --- | --- |
| A | 解压版另复跑两类页面，确认前队列各状态和列表行数均为 0，确认后 3 运行、6 等待。两份活动队列快照的任务 ID、标题均与入库元数据逐一匹配，collectionIndex 均为 1、2、4、5、6、7、8、9、10。表中四轮各 9 项，36 份成品及元数据全部符合上表。链接访问首页后按表中顺序逐页打开，同页仅访问首页，按钮顺序随集号变化。未生成第 3 集、广告、预告或两档 HLS 子任务。额外中文分离音轨由 acquisition.py 第 2 集专项验证，未在成品中检查音轨。 |
| B | 两类页面都保留第 7 集选中态和 TVEpisode 声明，首次不加载媒体，12 秒超时后继续。先提交 1、2、4、5、6、8、9、10，再补取 7。只多访问或点击一次 7，两轮各 9 份成品核对通过。另测移除播放器后接管、跳过再补交。 |
| C | [选集模型](../../../tests/tst_episodes.qml)和 [WebView2](../../../tests/web/selection.qml) 验证范围缺口、冲突、同号跨季、分组和刷新保留。实跑倒序与按钮重排。无可识别列表时跨页手选见 G。 |
| D | preview.py 核对绿色 MP4 正片与青色 TS HLS，均 16 秒，另测超限、403、受限和超时。selection.qml 检查切换、取消和关闭后连接释放。无额外下载、工作目录为空。预览及 linked-review 出现 QWindowsPipeWriter 写入警告，画面断言通过。主路径的 fMP4 HLS 无法取样。 |
| E | 两类页面在第 2 集停止后动作仅 1、2，未打开 4。停止后继续、手动离页、重取后迟到事件见 [获取测试](../../../tests/tst_acquisition.qml) 和 selection.qml。same-faults 中公共片头未自动匹配，换签见 M。 |
| F | 实际归档见 A。[应用服务](../../../tests/tst_applicationservice.cpp) webEpisodeArchive、webEpisodeRestart 和 failedEpisodeRecoveryWithoutPublicPage 用临时库及测试后端核对重建、重启换源、保留标题参数与暂停意图。selection.qml 拒绝用第 5 集替换第 4 集。未对真实远端过期地址实测。 |
| G | selection.qml 的 1100 浅色、620 深色和 [退出对话框](../../../tests/tst_queueexit.qml) 通过。解压版网页播放器全屏时资源栏宽度 380 → 0，退出恢复 380。将 WebView2 运行目录指定为空目录模拟不可用，出现安装或更新提示，普通 MP4 仍入库（63）。另测直贴 M3U8（37）、无选集页跨页手选两条（A6、49）。粘贴用 resolveUrl 输入，未改系统剪贴板。 |
| H | B 两轮注入 Cookie 与签名标记 OGQA-CANARY，应用日志、活动及结束队列、库文件和 ZIP 解压内容均未检出。授权头错误脱敏由应用服务测试覆盖，preview.py 检查随机标记、样本清理。未将 WebView2 进程缓存等同于预览文件。 |
| I | 解压版同一会话复核。固定地址样例开启 gate，仅给第 7 集增加第二个播放器。第 4 集自动切换失效，展开模拟点击「继续播放」，再点「继续」。第 7 集两候选留待核对，8–10 正常。最后按样例正片地址选定一次，确认前 0 行，提交 9 项。页面访问仅首页，接管记录仅 4。成品 9/9，第 7 集仅一份，标记 92，未选入 CA。另跑 linked-review，补取后保留改名、中文音轨和本次质量。 |
| J | same-gate 只换标题并预取第 5 集时未错误匹配。same-stale、same-rebuilt、same-competing 均只留第 8 集待核对。 |
| K | linked-fold、same-fold 第 2 集收起后完成且未自动提交。linked-gate、same-gate 收起后停在第 4 集，保留两条，入口提示待接管，展开后页面模拟播放、继续到完成。 |
| L | selection.qml 初次只识别 1–5，提示缺 6–10。展开、重新识别后仍选 5 集且改名保留，切组再返回保留各组选择。 |
| M | 应用服务及 [票 09](09-episode-identity.md)、[票 10](10-episode-recovery.md) 的隔离回归覆盖换签、改名、换质量、活动、暂停、失败、入库及跨季同号。失败不自动重提。 |

本机复查材料位于构建目录 `build/v07qa/`（不随仓库或 ZIP 分发）。`additional.log`、`timeout.log`、`combined.log` 记录页面动作与成品标记，对应轮次子目录内保留应用日志、抽样队列及合成成品。

### 包与限制

为保留旧包，以 scripts/package.bat 的临时副本调整仓库定位和输出根，其余打包步骤相同。`out/release-v0.7/OctoGrab-win64.zip` 共 43,062,865 字节，SHA-256 为 `22ae8aab1162ce014954adc41f87dc242c1d42b97415fbdb35a6924aea4af06e`。1,364 个文件逐个与部署和解压目录比对一致，version.txt 为 OctoGrab 0.7.0。单 EXE，含 app-local CRT，无测试程序、测试页、原型、驱动或 PDB。

包外驱动首次跨页手选重复操作了已提交资源，改为只操作一次后两项均入库。部分直接结束 Qt 事件循环的轮次出现 WebView2 临时目录释放警告，手选和停止测试曾等待退出 8 秒超时。改为先结束网页会话再退出，复跑正常。上述驱动退出不代表用户点关闭时的结果，未验证系统强杀后的清理。

### 2026-12-28 · 收尾复查

以 v0.6 最后一笔提交 `9c54e39` 为基线，核对[规格](../spec.md)、[任务依赖](../plan.md)、[单集身份](../../../docs/adr/0019-web-episode-identity.md)和界面契约。下列修订仍属 v0.7，原始验收和原 ZIP 保留供比对。

| 涉及场景 | 复现与修订 | 回归依据 |
| --- | --- | --- |
| C、J、L | 同名组选集控件换季或换单集后仍可能被点击。刷新不把改名和勾选转给另一集，点击前检查原标识，两类页面在采样时遇到明确冲突都停下接管。 | `58751cc` · [刷新](../../../tests/tst_episodes.qml)与 [WebView2 换季](../../../tests/web/selection.qml) |
| D、E | 多播放器进入核对后才收到的直播限制原本会被忽略。允许已知子清单回填原轮次，撤销失效选择。同轮重读主清单保留限制与时长。 | `1924cf0` · test_latePlaylistRestriction、test_repeatedManifestKeepsRestriction |
| F、M | 缺少稳定标识的任务换源后，暂停重启及入库重建均按最新地址摘要查重。原任务键不变，地址摘要不作为稳定单集身份。 | `1eb65f0` · [webEpisodeFallbackAfterReplacement](../../../tests/tst_applicationservice.cpp) |
| J | 已找到候选但集号证据不完整时，超时后可「留待核对」，继续后续集。明确冲突时不提供该操作。须手选并确认才提交。 | `84ab48c` · test_takeoverManualReview |
| F、G | 不同来源页手选相同地址不沿用另一页的剧集信息。修正空字段分隔符、预览错误指引、按压反馈、数字与行高。 | `3073fa1` · test_manualSubmissionUsesSamePageIdentityOnly、test_recoverOneEpisode、test_restrictedPreview |
| A、E | 同页第 8 集偶发未匹配。将子清单安排在主清单前返回可稳定复现，主清单时长为 0。现按来源、地址和轮次合并待发布子清单的时长与限制，复验时长 10 秒。 | `01006f1` · [same-early](../../../tests/web/acquisition.py) |

本轮未调整上游、依赖、全局设置或版本号。最初的 same-fragment 失败后单独重跑通过，首次全量构建后 same-current 在第 8 集漏配。以上乱序回归覆盖了同样的漏配现象，未捕获最初两轮的完整响应时序。

### 收尾版便携包与复验

- **本地交付**　源码 `01006f1`，版本 0.7.0。沿用 scripts/package.bat 的安装、Qt 部署、app-local CRT 和系统 tar 步骤，另存为 `out/release-v0.7-01006f1/OctoGrab-win64.zip`。43,059,097 字节，SHA-256 为 `50be672e204e3c2318561e07477d0d63f7ed12f47cfa896fafb1d07f1710aa83`。ZIP 内 1,364 个文件逐一比对部署和解压目录，唯一 EXE 与本次构建一致。
- **构建**　首次增量编译后换源回归仍失败。当时 Ninja 对 medialibrary.cpp.obj 显示 0 项依赖。重新配置并全量编译后，该对象记录 159 项依赖，换源回归通过。随后修订 WebView2 清单归并，重新编译并链接程序与测试。未改构建配置或安装环境。
- **网页动作**　经 `scripts\devenv.bat python tests/web/acquisition.py` 串行运行，9 组同页和 4 组独立链接全部通过，包含新增的 same-early。仍使用真实 WebView2 和下载替身。原有焦点、候选地址、访问顺序及确认前零提交断言均保留。
- **最终回归**　`scripts\devenv.bat ctest --preset msvc-ninja` 通过 21/21（171.22 秒）。其中需额外样片的预览用例由 `scripts\devenv.bat python tests/web/preview.py` 单独运行，通过。预览与 linked-review 仍可见 QWindowsPipeWriter 写入警告，未影响画面断言。
- **实际下载**　沿用上文的包外驱动和隔离方式，重新生成本地合成媒体，实际调用托管后端。开发版和解压版各跑独立链接、同页按钮两轮主路径。解压版另跑两类页面第 7 集超时后先交 8 集再补 1 集，以及同页第 4 集接管、第 7 集双候选手选。共 7 轮，每轮确认前 0 行，最终 9 份正片。63 份成品逐项核对活动队列 ID、标题、原集号、播放列表、时长和上表的画面标记。第 3 集未加入，两次补取均只多访问或点击一次第 7 集。两轮补取注入的临时签名及 Cookie 标记均未在应用日志、抽样队列或库文件中检出。
- **边界与复盘**　首轮同页补取的包外脚本读取队列时把 episodeNumber 当作必填字段而中断，该轮未计入结果。转本地处理后队列会移除网页字段。脚本改按 collectionIndex 比对，网页字段存在时核对两种集号，缺失时要求已有本地产物。原中断瞬间的完整记录未保留，复跑通过。三轮独立链接测试在驱动退出时提示 Qt 引擎销毁时仍有对象在创建，进程正常退出。未验证真实外部平台、无插件首启或全新系统。保留本机复查材料于 `build/v07close/web.log` 和 `build/v07final/`，不随 ZIP 分发。

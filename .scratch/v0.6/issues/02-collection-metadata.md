# 02 · 合集元数据扩展：ID 与合集内序号

Status: done
Blocked by: None (can start immediately)

[产品规格](../spec.md) · 用户故事 8、11、14

## 交付行为

`Collection`（src/core/include/core/mediaentry.h）扩展可选 ID 与可选序号——注释里「等真有用途再加」的消费方本轮出现（票 06 分组合键、票 03 `{collection}`/`{index}` 占位符）。yt-dlp 解析侧 `collectionFromInfo` 读 `playlist_id` / `playlist_index`，频道判据（playlist_id==channel_id）不变；sidecar 的 collection 对象加 `id` / `index` 键，缺省整段省略。dtk 主页批等无 ID 来源保持只有标题，不猜。

## 验收条件

- [x] 播放列表与频道两类 fixture（fixtures/ytdlp/ 已有）解析出 ID；播放列表条目带合集内序号；频道判据回归不变。
- [x] sidecar 写读往返一致：有 ID/序号写全，缺省整段省略不写 null；老 sidecar（无新键）照常索引，collection 字段行为不变。
- [x] 导出清单带出新键（复用写侧序列化）；导入吸收与去重键行为不变。
- [x] 认不出的 collection.kind 只丢字段不丢条目的既有政策不变；新键读不懂时同样只丢该键。
- [x] 测试先红后绿；真窗口核对解析窗合集标题显示不受影响；注册表快照比对。

## Comments

2026-12-27 · 立项。序号来自 yt-dlp playlist_index（合集内第几条），单条解析无合集时整段无 collection，政策不变。本票只动元数据管线，不动 UI 分组（票 06）。

### 2026-12-27 — 落地记

**形状**：`Collection` 加 `std::optional<QString> id` 与 `std::optional<int> index`（注释「等真有用途再加」更新为消费方说明）。`collectionFromInfo` 判完频道不再丢弃 playlist_id，直接存进 id；playlist_index 走 optionalInteger 且 >0 门（与 fps 同一条门：0 按没报）。标题缺失整段不报、频道判据（playlist_id==channel_id）一字未改。sidecar 写侧 collection 对象有值才插 `id`/`index` 键（缺省不写键更不写 null）；读侧 id 只认非空字符串（QJsonValue::toString 对非字符串给空串）、index 只认正整数，读不懂只丢该键——与 kind 同一条「不丢条目」政策。导出/导入复用 sidecarObjectFor / entryFromSidecarObject，新键自然带出，零新序列化；吸收与去重键（平台+内容ID）既有测试全过。dtk 主页批聚合初始化 Collection{kind, title} 不受影响，新字段默认 nullopt。

**队列行一并扩展（元数据管线内的小延伸）**：encode/decode（src/core/downloadqueue.cpp）的 collection 段加 `collectionId`/`collectionIndex`。理由：kind/title 的队列持久化是 v0.5 票 06（重启恢复）引入的；不扩展的话，跨重启的任务恢复后入库会丢新键，与 spec「重启后按合集聚合有可靠依据」的目标相悖。老队列行无新键照常恢复（checksum 按行存储值校验，新旧行互不影响）；id 走 safeFailureReason 与 title 同待遇。新增 restoredQueueKeepsCollectionIdAndIndex 钉住往返与老行兼容。

**测试（先红后绿）**：解析侧播放列表 fixture 断言 id/逐条序号先红（nullopt≠PL…）再绿；频道 fixture 补 id==channel_id 与序号；新增内联 JSON 缺值门用例（id 缺→kind 回落播放列表、index 缺/0/非数字→nullopt）。应用服务：写侧有值写全/缺省省略先红再绿；fullyReportedCandidate 补 id/index 后重建往返先红再绿；新增老 sidecar 兼容、坏键矩阵（id 数字/空串、index 字符串/0/负数，只丢该键零警告）、队列往返三例。导出/导入测试补新键断言（复用序列化，随写读侧即绿）。解析 57 项、应用服务 223 项全过；全量 CTest 18/18，144.08 秒。

**真窗口验收（隔离库 build/accept-v06-02-lib，验后整删）**：YouTube 完整模式被上游 bot 门禁拦（「Sign in to confirm you're not a bot」；用部署的 yt-dlp CLI 独立复现，与 OctoGrab 代码无关；flat 模式可过但应用走完整模式）——改用公开 SoundCloud 合集（bradbreeck/sets/brad-breeck-we-bare-bears-reel，22 条，完整模式可解析）。深色：解析窗标题即合集标题「Brad Breeck - We Bare Bears」（resolveWindowTitle 路径）、22 条齐全；行内下载第一条入库，盘上 sidecar collection={id:172157602, index:1, kind:playlist, title} 与 CLI 输出一致，媒体/封面/sidecar 三件齐；主窗口播放列表 tab 1 条（已处理态）、频道 tab 0 条。设置窗切浅色：主窗口两 tab、解析窗标题与列表显示正常。主题复原跟随系统（0），正常关窗退出码 0。注册表终态与基线逐字 IDENTICAL（仅 smartMode 与 library/directory 两处临时值，验后复原删净）。

**环境发现（未改，留观）**：本机 cl.exe 输出中文「注意: 包含文件:」前缀，ninja `deps = msvc` 只认英文前缀 → .ninja_deps 零依赖 → 改头文件不触发重编，新旧布局混链崩（本次排查实测：复回头文件即绿、干净重建即绿）。建议 devenv.bat 设 VSLANG=1033 强制英文工具输出（属构建环境票，不在本票范围）。本票全程以干净重建规避。

**操作留观**：设置窗 ComboBox 闭盒聚焦时 Up/Down 直接改索引（Down+Down+Return 会跳两格）；popup 选项的坐标点击与 element_index 点击均落空，键盘路径可靠。
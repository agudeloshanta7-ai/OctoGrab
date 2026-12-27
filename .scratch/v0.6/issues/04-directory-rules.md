# 04 · 分目录规则与入库落点

Status: done
Blocked by: 01, 03

[产品规格](../spec.md) · 用户故事 4、6、7、15、16

## 交付行为

- 目录规则单选：不分目录（默认，现状）/ 按作者 / 按合集 / 按平台 / 按年份。目录段取对应字段（合集取标题、年份取上传日期），各自 sanitize 并限长；缺值回落库根目录，不造「未知」目录。
- `prepareIngest` / `destinationFor` 组装「库根 / 目录段 / 模板主名」落点：mkpath 子目录，destinationHash 持久化与恢复复核机制沿用（ADR-0017）——已落盘落点的任务不随模板/规则变更漂移。
- 模板与目录规则在入库时按当前设置生效（与 v0.5 Q7 库目录政策一致）；设置读取接缝留给票 05 接线，本票核心层接受参数注入。
- 任务详情（v0.5 票 04 的行内详情）展示预计保存路径：能估算时显示相对库根的完整路径，无法估算（直投等）沿用现有「入库时确定」提示。
- 整路径超长先砍标题段，不得产出无法落盘的路径。

## 验收条件

- [x] 五种规则各有落点测试：正常值、缺值回落库根、非法字符目录段、超长段截断；子目录 mkpath 失败按现有入库失败语义处理。
- [x] 同一作者两条同名视频在「按作者」规则下同目录保存，撞名序号与四落点关联（媒体/sidecar/jpg/srt）正确——路线图核心验收场景。
- [x] 入库中断恢复：prepareIngest 后改模板/规则再恢复，任务仍按原 destinationHash 落点收尾；换库目录行为沿用 v0.5 政策。
- [x] 封面转正、首帧兜底、字幕复制、删除联动在子目录落点下全链路通过（依赖票 01 递归重建）。
- [x] 任务详情显示预计路径；直投等无法预知产出的任务不虚报。
- [x] 测试先红后绿；真窗口浅深两主题核对；注册表快照比对。
- [x] 收口时立 ADR-0018（命名模板与分目录规则：入库时生效、缺值回落、老库不搬），按需修订 ADR-0017 落点段。

## Comments

2026-12-27 · 立项。同名不同 ID 的合集共用目录段可接受（文件靠主名区分）。磁盘空间估算（v0.5 票 11）按库目录所在磁盘检查，子目录同卷不受影响——实现时核对一遍。

### 2026-12-27 — 落地记

**形状**：目录规则与目录段住进票 03 的 `namingtemplate` 引擎（共享 sanitize/截断 helper，不另立模块）：`DirectoryRule` 枚举（None/Author/Collection/Platform/Year）+ `directoryRuleName`/`directoryRuleForName`（持久化名字往返，照 collectionKindName 先例）+ `directoryRules()`（预设列表，首项 None）+ `defaultDirectoryRule()` + `directorySegmentFor(entry, rule)`。`MediaLibrary` 加 `m_directoryRule`（构造即 None）+ `setDirectoryRule`/`directoryRule` 接缝。`destinationFor` 加 rule 参数，组装「库根 / 目录段 / 模板主名」：目录段空串回落库根；整路径预算收紧主名（见下）；destinationHash 兜底扫描从平铺改**递归**（票 01 留观项收掉）——复用重建的 `collectFiles` helper（collectSidecars 改为它的薄包装，junction 跳过逻辑共享，重建行为一字未改）。`prepareIngest` 选定落点后 mkpath 子目录（建失败按入库失败语义返回 false）；`ingest` 搬移前也 mkpath（恢复路 prepareIngest 校验分支不 mkpath）。`ApplicationService` 加薄转发 `setNamingPattern`/`setDirectoryRule`（照 setLibraryDirectory 先例，票 05 设置消费同此接缝）。

**目录段限长**：作者 40 / 合集标题 80（各沿用主名同档）/ 平台 80（通用段上限，真实平台名都很短）/ 年份天然 4 位。各自 sanitizeComponent（非法字符换空格 + simplified + 去尾点空格）+ truncateComponent。缺值（含 None）返回空串 → 回落库根，不造「未知」目录。

**整路径预算**：`kMaxLibraryPathLength = 255`（Windows MAX_PATH 260 之下留余量）。`renderNamingPattern` 加可选参 `maxBaseNameLength = 150`，实际预算取 `min(150, maxBaseNameLength) − reservedLength`——默认行为逐字节不变（既有 32 项原样过）。destinationFor 按「库根/目录段绝对路径 + 分隔 + 扩展名」占去的长度算出主名可用预算传给引擎，超长由引擎按「先砍标题段」政策重组装（平台与 ID 永不截）。

**预计保存路径**：模型 `setNamingContext(pattern, rule)`（AppSession 在 syncModels 从库注入，变更发 dataChanged 刷 TaskDetailsRole）；TaskDetailsRole 加 `savePath` 键 = 相对库根的「目录段/主名」（QDir::toNativeSeparators）。**扩展名不预猜**（入库时由产物定），故预计路径到主名止。直投载体行（row.direct）savePath 留空。QML `MainEntryRow` 详情行：savePath 非空显「保存位置  <相对路径>」，空显「保存位置  入库时确定」；库根绝对路径仍由工具条 SaveLocationPath 承载，详情行不再重复。

**测试（先红后绿）**：tst_namingtemplate +15（目录规则预设往返、五规则目录段正常/缺值/非法/截断、整路径预算先砍标题、min(150,…) 上限）→ 47 项。tst_applicationservice +17（五规则落点、缺值回落、非法段、超长段、mkpath 失败、同作者同名撞名四落点、中断恢复改设置认回原落点、换库不猜新落点、整路径超预算砍标题、子目录封面转正、子目录删除四件联动、**子目录首帧兜底端到端**——接 fakeffmpeg 真起进程抽帧落同子目录 jpg 并登记本地图）→ 243 项。tst_entrylist +3（预计路径显示、随命名上下文变、直投留空）→ 127 项。tst_visualfoundation 的 test_details 改断言预计路径（含目录段切换），74 项。全量 CTest 19/19。

**真窗口验收（隔离队列播种暂停任务，验后复原）**：浅色与深色两主题下展开任务详情，「保存位置」行均显相对主名 `[youtube] Rick Astley – Never Gonna Give You Up [dQw4w9WgXcQ]`（等宽字体、muted 色），不再显库根绝对路径；主题切换详情行随 Theme token 重绑。注册表终态与基线逐字 **IDENTICAL**（themeMode 复原 0、队列复原空、corrupt 备份删净）——本票 diff 不含任何 QSettings 写入（规则/模板是核心默认值，设置持久化归票 05）。

**文档**：立 [ADR-0018](../../../docs/adr/0018-naming-and-directory-rules.md)（入库时生效、缺值回落、老库不搬、代价）；修订 [ADR-0017](../../../docs/adr/0017-download-queue.md) 落点段（递归兜底 + 指向 0018）；GLOSSARY 加「目录规则」；ui.md 屏幕骨架详情行补预计路径契约。

**留观**：设置窗「归档」分类与规则/模板编辑入口归票 05；本票核心层与服务转发接缝已就位。预计路径只到主名（扩展名入库才定）是有意的诚实口径，不预猜容器。磁盘空间估算核对（立项 Comments）：`volumeSpace` 走 QStorageInfo 卷级查询、按 `m_library.directory()` 库根查可用空间，子目录与库根同卷，分目录不影响估算——无需改动。

**复查留观（code-review 两轴，固定点 44cf13e）**：Standards 无硬违规；Spec 复跑全量绿属实。三条固有边界如实注记，均不扩 scope 重设计：
- **预计路径是估算**（Spec a2 / Standards 重复项）：模型 `data()` 与 `destinationFor` 各组装一次「目录段+主名」，但预计刻意不带扩展名/撞名序号/整路径预算——这些入库时才定，无法预知。撞名两条预计同名、极深库根下实际主名更短，均属有意；落点组装唯一权威在 `destinationFor`，模型注释已钉住此口径。不为两处共享一个只省两行调用的 helper（不提前抽象）。
- **搬移前中断 + 改设置**（Spec a1）：destinationHash 单向、原路径未持久化，搬移**前**中断且改了设置时校验分支重算不符、扫描无果→入库失败。这是 ADR-0017 哈希落点机制的固有限制（平铺时代同样），本票「沿用」而非引入；测试钉的是搬移**后**中断（真实风险窗口）认回原落点。要支持搬移前漂移恢复须持久化原路径（队列格式 + ADR-0017 改动），归将来票。
- **病态深库根**（Spec c）：库根+目录段 overhead≥255 时预算≤0，引擎砍尽标题/作者/合集但平台与 ID 永不截，路径仍可能超 MAX_PATH——「ID 永不截」与「路径可落盘」两政策在极端处冲突。真实库根远不到此深度，测试钉正预算情形；不为此放弃 ID 永不截政策。
# 05 · 归档设置与路径预览

Status: done
Blocked by: 03, 04

[产品规格](../spec.md) · 用户故事 1、2、3、4、6

## 交付行为

设置窗新增第七类「归档」（appsession.cpp 两张表 + SettingsWindow.qml 加 CategoryPage，排在「常规」之后）：

- 命名模板区：预设下拉 + 自定义模板编辑框 + 占位符说明；选预设时编辑框显示对应模板串可继续改。复用票 03 校验函数，无效模板当场提示、不生效、不持久化。
- 分目录区：五种规则单选（不分目录为默认）。
- 实时样例预览：用固定样例条目（含作者/日期/合集/序号齐全与缺值两组）展示「库根 / 目录段 / 文件名」完整相对路径，随模板与规则编辑即时更新。
- QSettings 持久化；深链键表补「归档」入口。常规页「媒体库」小节加一行指向归档分类的提示（换模板只影响新下载）。

## 验收条件

- [x] 预设切换、自定义编辑、非法模板提示、目录规则切换全部可用；设置重启后保留。
- [x] 预览路径与票 04 实际落点一致（同一引擎产出，不许两套实现）；缺值样例展示省略与回落效果。
- [x] 更换模板/规则后新下载按新规则落盘，已有文件与已排队任务落点不动（与票 04 联合验证）。
- [x] 设置窗深链、左栏导航、常规页提示行正常；既有六分类回归不变。
- [x] 真窗口浅深两主题、窄窗验收；契约测试与样张随迁；注册表快照比对（QSettings 键新增在预期内）。
- [x] 收口时回写 ui.md 归档设置页契约。

## Comments

2026-12-27 · 立项。独立分类而非塞常规页：模板编辑 + 占位符说明 + 双组预览的内容量超出一个小节。样例条目用内存构造，不依赖真实媒体库。

### 2026-12-27 — 落地记

**形状**：核心 `namingtemplate` 加纯函数 `archivePreviewPaths(pattern, rule)`——两组固定样例（齐全 = fullEntry 同值；缺值 = 仅平台/ID/标题）经 `directorySegmentFor` + `renderNamingPattern`（与入库落点同一引擎）渲染成相对库根「目录段/主名」、native 分隔符、到主名止不预猜扩展名（与票 04 任务详情预计路径同口径）；主名为空（非法模板）该条空串。AppSession 加归档属性组（namingPresetLabels/Index、namingPattern、namingPatternError、directoryRuleLabels/Index、archivePreviews）共用 `archiveChanged` 通知；动作 `setNamingPresetIndex`（末项自定义 no-op）/`commitNamingPattern`（复用票 03 校验，A 案非法红字不生效不持久化）/`setDirectoryRuleIndex`（存名字）。生效模板/规则真相住 `m_service.library()`，本层只持红字；提交经 `syncModels` 刷新任务详情预计路径（票 04 接缝）。两键 `library/namingPattern`、`library/directoryRule`，启动认不出/非法不猜留默认。设置窗插「归档」CategoryPage 于 pageIndex 1（常规后），连接/yt-dlp/抖音/微信/dtk 顺移 2–6；深链键表补 `archive`；常规页媒体库节加 RichText 链接行深链归档。分目录用 ComboBox 单选（复用既有控件，不新建 RadioButton）。

**测试（先红后绿）**：tst_namingtemplate +7（默认平铺双样例、按作者缺值回落、日期前置缺值省略、按年份回落、合集规则+预设、按平台双段、非法模板空串）→ 54 项；示踪项先红（空桩）后绿。全量 CTest 19/19。样张 preview.qml 加归档卡三态（默认平铺 / 按作者+作者前置 / 480px 窄窗）+ 设置窗外壳导航扩七类，期望张数 72→78，gallery_preview 过。

**真窗口验收（Computer Use 驱动，验后复原）**：浅深两主题下归档页三节渲染正确；常规页「归档」链接深链生效；预设切换编辑框与双组预览联动（日期前置缺值省略日期）；非法模板红字「未知占位符」且预览保持上次合法值不生效；自定义模板提交盒面落「自定义」、红字清除；按作者规则齐全加「Rick Astley\」段、缺值回落库根；重启后自定义模板+按作者+主题完整保留。注册表使用时恰新增 namingPattern/directoryRule 两键（themeMode 随验收切换），验后删键复原，终态与基线逐字 **IDENTICAL**。

**留观（如实）**：① 分目录用 ComboBox 而非 RadioButton：基础层无 RadioButton 控件，单选语义由 ComboBox 满足，不为此新建控件（组件归属规则）。② 真窗口自动化键入受 IME 干扰、焦点切换会触发 editingFinished 提交，个别 UI 断言（自定义槽不抹草稿）被混淆未能干净隔离，该保护为两行条件经读码确认；活预览/当场红字/键入不提交/预览回落均已真窗口实证。

### 2026-12-27 — 复查修正（code-review 两轴，固定点 d9f6392）

Standards 无硬违规；拼接重复等判断项沿用票 04「不提前抽象」裁定。Spec 四条已修：
- **实时预览**（spec 故事 3 / 票面「即时更新」）：加 `previewNamingDraft` 活草稿接缝，TextField `onTextChanged` 每键入刷新预览与红字——草稿合法跟草稿走、非法回落上次生效值（不产半截路径）；提交边界才生效/持久化。真窗口实证：非法草稿键入即红字、预设盒不翻（未提交）、预览保持上次合法值。
- **自定义槽抹草稿**：预设盒 `onActivated` 加 `currentIndex < labels.length-1` 守卫，末项「自定义」不覆盖编辑框，非法草稿与红字留存指向仍在的文本。
- **落盘自愈**：`commitNamingPattern` 合法即 `storeValue`（即使与生效值同），注册表被手改坏时重提交同值写回自愈；`setNamingPattern`+`syncModels` 仍仅在值变时跑。
- **窄窗实证**：样张加 480px 窄卡（窄于最小窗 720 的右 pane 内容宽约 496），真渲染换行不溢出，补上窄窗验收的渲染证据。
ui.md 骨架 19 随改（活预览口径、自定义槽守卫、落盘自愈）。全量 CTest 19/19 复跑绿；注册表验后复原（删 library 键、themeMode 回 0）。
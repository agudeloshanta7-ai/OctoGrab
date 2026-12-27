# 03 · 命名模板引擎

Status: done
Blocked by: 02

[产品规格](../spec.md) · 用户故事 1、2、5、15

## 交付行为

核心层（MediaLibrary 一侧）新增命名模板引擎，替换固定的 `libraryBaseName`：

- 占位符 `{title}` `{author}` `{platform}` `{id}` `{date}` `{resolution}` `{collection}` `{index}`。`{date}` = ISO 年-月-日，`{resolution}` = 高度加 p（1080p），`{index}` = 合集内序号（票 02 字段），`{collection}` = 合集标题。
- 预设若干套，默认 = 现行 `[平台] 作者 - 标题 [内容ID]`（升级零感知）；其余预设均含 `{id}`。具体预设串立票实现时定，写进票面落地记。
- 自定义模板解析与校验：未知占位符、空模板、纯非法字面量视为无效，返回明确错误，不生效。
- 缺值整段省略并带走相邻分隔符（沿用现行作者省略规则）；sanitize、标题 80 / 作者 40 / 主名 150 截断预算、撞名 ` (N)` 序号机制一字不改。

本票只做引擎与测试，设置入口在票 05，落点组装在票 04。

## 验收条件

- [x] 默认预设的输出与现行 `libraryBaseName` 逐字节一致（既有命名/截断/撞名测试全部原样通过）。
- [x] 每个占位符的取值、缺值省略（含分隔符）、sanitize 与截断有逐条测试；`{index}` 无序号、`{collection}` 无合集时整段省略。
- [x] 无效模板（未知占位符/空/纯非法）返回错误且不产出文件名；校验函数可供设置页复用（票 05）。
- [x] 撞名序号在自定义模板下照常工作：同一作者两条同名视频（模板不含 `{id}`）得到 ` (2)` 后缀，四个落点（媒体/sidecar/jpg/srt）冲突检测不变。
- [x] 主名超预算时先砍标题段；平台与内容 ID 占位符永不截断的政策保留。
- [x] 测试先红后绿；注册表快照比对（本票不应有注册表写入）。

## Comments

2026-12-27 · 立项。`{index}` 消费票 02 的序号字段，故阻塞于 02。引擎输出主名（不含扩展名与目录），扩展名仍由产物决定；目录段组装归票 04。

### 2026-12-27 — 落地记

**形状**：核心层新增 `src/core/namingtemplate.{h,cpp}`（纯函数，只依赖 QtCore）。公开接缝四个：`namingPresets()`（预设列表，首项即默认）、`defaultNamingPattern()`、`validateNamingPattern(pattern)`（合法 nullopt / 非法错误描述，供票 05 设置页复用）、`renderNamingPattern(entry, pattern, reservedLength)`（产主名，非法模板返回空串不生效）。`medialibrary.cpp` 里固定的 `libraryBaseName` 连同 sanitize/截断/去尾点空格三个 helper 与 80/40/150 常量整体迁进引擎；`destinationFor` 改调 `renderNamingPattern`，撞名 ` (N)` 后缀与四落点冲突检测一字未改。`MediaLibrary` 加 `m_namingPattern`（构造即默认）+ `setNamingPattern`（非法返回 false 保留原模板）/ `namingPattern()` 接缝——票 05 设置入口的消费点，本票不接 UI。

**预设串（立票实现时定）**：
1. 默认（平台 + 作者 + 标题）`[{platform}] {author} - {title} [{id}]`
2. 日期前置 `{date} {title} [{id}]`
3. 作者前置 `{author} - {title} [{id}]`
4. 纯标题 `{title} [{id}]`
5. 合集序号 `{collection} {index} - {title} [{id}]`

除默认外均含 `{id}`；自定义可不含，唯一性由撞名序号兜底。

**缺值省略规则**：模板解析为字面量/占位符序列；空占位符整段省略，相邻的「纯分隔符字面量」（全由空白与连接标点 `-_.·–—~/+=,;:` 构成）一起带走。方括号/圆括号是结构字符不算分隔符——「] 」「 [」缺值时保留，「 - 」任一侧缺值时带走。这条规则恰好复现现行作者省略：默认预设缺作者得 `[平台] 标题 [ID]`，作者标题都缺得 `[平台]  [ID]`（中间双空格，与现行逐字节一致，有专测钉住）。字面量里的非法字符换空格但不做 simplified/去尾（结构空格不能被洗掉）。

**截断预算**：各段先按档截（标题 80 / 作者 40 / 合集标题按标题同档 80；平台/ID/日期/分辨率/序号不截），组装后超 150−reserved 时按溢出量从右侧先砍标题、再作者、再合集，重组装直到落入预算；平台与 ID 永不截（撑满也不截，与现行政策一致）。`{date}`=ISO 年-月-日，`{resolution}`=高度+p（0/缺失按没报），`{index}`=合集内序号（0/缺失按没报），`{collection}`=合集标题。

**校验**：空/纯空白、未知占位符、未闭合 `{`、多余 `}`、纯非法字面量（无占位符且字面量洗后为空）均返回错误；合法字面量串（如 `myfile`）与含占位符模板放行。

**测试（先红后绿）**：新 `tst_namingtemplate`（无 GUI，31 项）——默认逐字节（含缺作者/双缺双空格边界）、逐占位符取值、各缺值省略带分隔符、序号 0 按没报、分辨率/日期格式、sanitize、标题 80/作者 40 截断、平台与 ID 永不截、主名预算先砍标题（独立算出 47 标题+100 ID=150）、reserved 缩预算、校验矩阵（空/空白/未知/未闭合/多余}/纯非法/合法）、非法渲染产空名、预设均含 {id} 且通过校验。首片默认逐字节先红（空串）再绿。应用服务新增 3 项经 MediaLibrary 接缝：自定义模板不含 {id} 两条同名视频得 ` (2)` 且四落点各齐不串、四落点（媒体/json/jpg/srt）任一被占即顺延、非法 setNamingPattern 拒绝保留默认且入库仍现行命名。既有命名/截断/撞名/sidecar 用例原样全过（逐字节一致 oracle）。全量 CTest 19/19，143.35 秒。

**注册表与真窗口**：本票纯核心引擎 + 测试，diff 不含任何 QSettings / UI 改动，无注册表写入（验收项「本票不应有注册表写入」由构造满足）；无界面变化，浅深两主题真窗口验收不适用（设置页 UI 归票 05）。

**环境**：沿用票 02 留观，构建全程 `VSLANG=1033` 强制英文工具输出规避 cl 中文前缀破坏 ninja 依赖；未改 devenv.bat（属构建环境票）。

### 2026-12-27 — 复查修正

code-review 两轴（固定点 1f65a5a）。Standards 无硬违规、Spec 无缺失无蔓延。

- **修（Standards Duplicated Code）**：`sanitizeComponent` 与 `sanitizeLiteral` 的非法字符替换循环逐字重复，提取共享 `replaceIllegalChars`，两者共用（差异仅 simplified/去尾，仍各自保留）。
- **修（Standards 注释误导）**：namingtemplate.h 原称非法返回空串「调用方据此回落默认模板」，但 MediaLibrary 靠 setNamingPattern 前置校验并无回落——改为「MediaLibrary 经 setNamingPattern 前置校验，只用合法模板」。
- **修（惯例）**：两个新文件补末尾换行（仓库源文件均以 \n 结尾）。
- **驳回（Standards Repeated Switches）**：占位符名散落 isKnownPlaceholder/placeholderValue/truncatable 三处——8 个、单文件、规模小，复查亦判可接受；收敛为 name→取值 map 属票 04/05 扩展时再议，不在本票提前抽象。
- **Spec 截断边界（钉住有意行为）**：复查指出超长 ID 把主名预算压到标题砍空时，旧实现截拼好的 middle 会留悬空 " -" 残段，新实现按缺值省略政策干净带走分隔符。核：这是更符合「先砍标题段」政策的有意行为，内容 ID 实际很短（此边界需 ID≈95 字符，不现实）；补 `longIdBudgetDropsTitleAndSeparatorCleanly` 钉住新政策（标题与分隔符干净省略、作者与 ID 一字不动、≤150）。复查另提「标题内 . 后截断旧保留点」前提不成立——旧 `truncateComponent(middle)` 同样去尾点，两侧一致，无需改。
- **「逐字节一致」口径如实注记**：既有测试输入与现实输入逐字节一致（含缺作者、双缺双空格边界，均有专测）；极端超长 ID 预算压缩按干净省略政策（已钉住），不复刻旧的悬空残段怪癖。验收括号内「既有测试原样过」满足。

修正后引擎 32 项、全量 CTest 19/19，141.98 秒。
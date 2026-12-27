# 07 · 封面网格视图

Status: done
Blocked by: 06

[产品规格](../spec.md) · 用户故事 10

## 交付行为

「播放列表」「频道」两个合集 tab 增加列表 / 封面网格切换：

- 切换按钮放工具条（照排序按钮 + 菜单的现成模式），选择持久化（QSettings），下次打开沿用。
- 网格 = GridView 封面卡片：16:9 封面 + 合集标题 + 条目计数；封面来源与骨架占位政策与实体行一致。
- 网格卡片点击进入合集详情，与列表行同一导航；详情保持列表形态不变。
- 只作用于两个合集 tab；其余分类与下载队列不受影响。

## 验收条件

- [x] 列表/网格切换即时生效、重启保留；两个 tab 各自记忆或共用一个偏好（实现时定，写进落地记）。
- [x] 网格在 10、100、500 个合集下滚动流畅（模型复用票 06 聚合结果，不重复计算）。
- [x] 窄窗（640px）下卡片不溢出不截断标题；长标题按主题契约省略。
- [x] 真窗口浅深两主题验收；契约测试与样张随迁；注册表快照比对（新增偏好键在预期内）。
- [x] 收口时回写 ui.md 网格卡片契约（尺寸、密度、占位）。

## Comments

2026-12-27 · 立项。全源码首个 GridView；delegate 纯属性注入的既有接缝照用。卡片视觉契约以 docs/design/ui.md 主题 token 为准，不另造颜色字号。

2026-12-27 · 落地。**偏好定案：两个 tab 共用一个**（票面允许二选一，取简单者）：AppSession `collectionGridView`，键 `appearance/collectionGridView`（bool 默认列表），QSettings 持久化下次沿用；详情保持列表形态不受偏好影响。UI 新增 `CollectionCard`（16:9 封面复用 Thumbnail + 标题单行右省略 + 计数等宽独占一行，纯属性注入，悬停/焦点/键盘照实体行）；Main.qml tab 行视图切换钮照排序钮 + 菜单模式（两可勾项、glyph 随状态换 E80A/E8FD），GridView 与实体行列表共用 `app.collections` 不重复计算、藏的那份模型置空，计数与空态取上屏那份。Theme 新增 collectionCardWidth/CoverHeight/Height/GridGap 四尺寸令牌与 iconGrid/iconList（两族栅格化比对，build/probe/icons.png）。测试先红后绿：图标钉死断言 + CollectionCard 契约两条（tst_visualfoundation 76 项）；样张每主题加三张（网格四列两行含焦点环 / 窄窗两列 / 视图菜单弹层，expected 78→84，README 随登）；全量 20 项绿。真窗口验收（Computer Use 驱动，验后复原）：lib10 列表→网格即时、点卡片进详情列表形态 + 返回导航、返回保留网格、频道 tab 共用偏好且骨架占位在位；重启直接落网格（持久化成立）；640 窄窗两列不溢出、长标题右省略；浅深两主题（深色经设置窗主题下拉活切）；lib100 / lib500（250 播放列表行）滚到底回顶流畅、抓到真悬停底纹；「全部」1000 条形态不动无视图钮。注册表快照比对：代码恰新增一键 appearance/collectionGridView（验收另临时改 library/directory 与 themeMode，属验收setup非代码），验后删键复原，终态与基线逐字 IDENTICAL。ui.md 骨架 20 尾句 + 骨架 21 + 组件表 CollectionCard 回写。

2026-12-27 · 验收期两处自纠：造库脚本 else 分支漏 f 前缀致频道文件名带冒号、被 NTFS 写成替代数据流（频道 tab 空），修脚本重造库后复验通过，非产品问题；样张焦点环一度"看不见"是缩图误判 + 诊断读回有效可见性（skill 已知陷阱），裁剪放大确认环在图上。

2026-12-27 · 复查修正（code-review 两轴）。Standards：Theme 卡片注释「1280 落四列」算错（floor(1248/240)=5，与 ui.md 骨架 21 及实窗五列一致），改注释；其余气味项（CollectionCard/Row 形状重复、visible/model 条件双写、样张 delegate 重复）均被仓库组件归属与样张先例背书，不动。Spec：无缺项无越界；落地记「76 项」经复跑实测 Totals: 76 passed 核实（静态函数计数漏 init/cleanup 例）。全套复跑绿。
# 视觉地基样张

`preview.qml` 是票 10 的人工验收物：把 `OctoGrab.UI` 的基础控件按 **一个控件 × 一个状态 × 一套主题**
铺开，每格截一张小图，用来对照 `docs/design/ui.md` 逐项过。它不是断言测试（断言在
`tests/tst_visualfoundation.qml`），跑完不判定对错，图给人看。

## 跑

先构建，再跑（会开真窗口、真移鼠标，别用 `-platform offscreen`，见下面的限制）：

```bat
scripts\devenv.bat cmake --build --preset msvc-ninja
scripts\devenv.bat ctest --test-dir build/msvc-ninja -R gallery_preview -V
```

已经挂进 ctest（名字 `gallery_preview`），所以跑全量 `ctest` 也会顺带出图，代价是窗口闪十几秒。

不走 ctest 直接跑（截图落在当前目录，所以先 cd 过去）：

```bat
cd build\msvc-ninja\tests\shots
..\..\tst_visualfoundation.exe -input ..\..\..\..\tests\gallery\preview.qml
```

## 产物

`build/<preset>/tests/shots/`（构建目录，不入库）：

| 文件 | 内容 |
|---|---|
| `<控件>-<状态>-<light\|dark>.png` | 单格小图，如 `button-primary-hover-dark.png` |
| `combobox-popup-<主题>.png` | 下拉弹出层整窗截图（分层只靠 1px 边框，见 ui.md「阴影」一节） |
| `menu-popup-<主题>.png` | 就地展开的菜单整窗截图（票 04：出处那一格的覆盖下拉） |
| `ticket03-controls-<主题>.png` | 票 03 的 tab 行 / 行尾动作 / 空态整列 |
| `ticket03-dialog-<主题>.png` | 删除确认对话框连模态遮罩的整窗截图 |
| `ticket04-controls-<主题>.png` | 票 04 的出处徽章三态与失败行整列，加票 17 的 URL-only 行两态（待下载 / 失败） |
| `entryrow-columns-<主题>.png` | 混后端库行四叠（yt-dlp / douyin-downloader / wx_channels_download / dtk）：已处理徽章 / 数值列 / 水印徽章右缘的列位对齐（2026-11-12 复审补，票 23 加 dtk 短名行） |
| `ticket22-controls-<主题>.png` | 票 22 的格式盒子三态（保持原样 / 已选目标 / ffmpeg 缺失灰掉）与转换两态的行（等待转换 / 转换中 x% / 转换中…） |
| `ticket22-menu-<主题>.png` | 票 22 的格式菜单两级弹出层：封装/编码两个子菜单，父项带右箭头、当前项打勾 |
| `ticket23-dtk-<主题>.png` | 票 23 的 dtk 卡两种形态（已连通带版本 / 未测试带引导）与全灰档位列 |
| `ticket23-tier-popup-<主题>.png` | 票 23 路由到 dtk 时档位下拉的弹出层：质量阶梯全灰，每项带原因 |
| `ticket01-paste-entry-<主题>.png` | v0.2 票 01 的工具条左段新形状：「粘贴链接」Primary 按钮 + 紧跟的「智能模式」灯泡 Switch（v0.3 票 03 起）+ 类型下拉，静置与解析中两态 |
| `v03ticket03-smart-mode-<主题>.png` | v0.3 票 03 的 Smart Mode 开关三态：开（绿轨道白拇指 + 绿灯泡）/ 关（白底灰边 + 灰灯泡）/ 禁用 |
| `ticket05-batch-<主题>.png` | 票 05 的批量行四态与操作条三态（票 05 落地时漏登，票 06 补上） |
| `ticket06-tiers-<主题>.png` | 票 06 的档位下拉两种上下文（全可用 / 抖音灰掉音频与 4K），加微信卡上的档位说明行 |
| `ticket06-popup-type-<主题>.png` | 票 06 类型下拉的弹出层：音频档灰掉，原因跟在项后面 |
| `ticket06-popup-quality-<主题>.png` | 票 06 档位下拉的弹出层：4K 档灰掉，原因跟在项后面 |
| `ticket07-cards-<主题>.png` | 票 07 的三张后端状态卡（更新态 / 自备目录缺项 / 托管下载中），douyin 卡上带票 17 的直投预告行 |
| `ticket08-proxy-<主题>.png` | 票 08 的代理常驻芯片四态 + 微信状态卡上的起停那一行（停止态 / 运行态） |
| `ticket08-dialog-<主题>.png` | 票 08 的启动代理确认对话框（提权与改系统代理走对话框那一档） |
| `v06ticket07-grid-<主题>.png` | v0.6 票 07 的封面网格卡片列：有封面 / 骨架 / 长标题省略 / 焦点环，四列两行 |
| `v06ticket07-grid-narrow-<主题>.png` | v0.6 票 07 窄窗态：640 窗内容宽 608 落两列，卡片不溢出不截断 |
| `v06ticket07-view-menu-<主题>.png` | v0.6 票 07 视图切换钮的菜单弹出层：列表 / 封面网格两可勾项 |
| `page-<主题>.png` | 整页截图，看密度与对齐 |

状态名固定五个：`rest / hover / active / focus / disabled`。ProgressBar 与 ScrollBar 没有
hover/active 语义，同名文件里放的是各自有意义的档（进度 0 / 35% / 100% / 不定态 / 停用，
滚动条 静置 / 悬停 / 拖动 / 挂在 ScrollView 上），文件名不变，看图时按控件读。
第六档 `extra` 给「五个状态之外还有一档要看」的控件：CheckBox 的半选（票 05 的全选框要用）、
MenuItem 的选中态（票 04 的覆盖下拉里要看得出当前用的是哪个后端）。

## 为什么每格垫一层底色

控件本身有透明的部分（ghost 按钮的静置底、焦点环外圈）。不垫 `canvas.default` 的话 PNG 是
透明背景，深色那批在任何看图器里都会被衬成白底，看起来像颜色错了。

## 已知限制

- **hover 只能靠真鼠标**：`Control.hovered` 是只读的，QtTest 用 `mouseMove` 移过去才生效，
  所以这个样张必须有真窗口，跑 offscreen 出不来 hover 那一列。
  **后台会话里鼠标事件送不达**，而 `grabToImage` 离屏渲染照样出图，hover 那一列会静默变成
  rest 态的假图；送不达时样张页打 `GALLERY 警告 hover 未送达`，看到这条就当该列不存在。
  要在前台真桌面上跑，hover 列才作数。
- **深色主题也只能在真平台上切**：offscreen 忽略 `Qt.styleHints.colorScheme` 的写入，
  两套主题会出一样的图。
- 跑的时候别动鼠标：脚本在逐格移鼠标，抢焦点会让 hover 那一列抓空。
- 一轮约 70 秒。出图数随票增长（票 10 落地时 114 张，票 08 后 128 张），别拿固定数字当判据；
  目录里出现本表没有的文件名就是上一轮的残留，直接删。

## 加一格

在 `preview.qml` 的 `Grid` 里加一个 `Cell { <控件> { anchors.centerIn: parent; ... } }`，
然后把控件 id 追加到 `matrix` 里对应控件的 `cells` 数组。抓图抓的是 `control.parent`
（也就是那个 `Cell`），所以控件必须是 Cell 的唯一子项。

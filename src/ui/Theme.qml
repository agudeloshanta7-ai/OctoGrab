pragma Singleton

import QtQuick

// docs/design/ui.md 的 token 表在这里落成响应式属性。命名按 group.role → groupRole（ADR-0006）；
// 一律扁平——嵌进 var 对象里的颜色不会随主题切换重绑。
QtObject {
    // ---- 主题 ----

    // 跟随系统 colorScheme；设置窗要覆盖时直接给 Qt.styleHints.colorScheme 赋值（Qt 6.8 起可写）。
    // 该属性带 NOTIFY，所以下面每个 token 都是活绑定：切主题不用重启窗口。
    readonly property bool dark: Qt.styleHints.colorScheme === Qt.ColorScheme.Dark

    // ---- 字体族 ----

    // 族名在这里只作启动体检与契约对照：真正的选族在 C++ 侧（src/app/fontsetup.cpp）——
    // 应用默认字体带 [本族, Microsoft YaHei UI] 两个族，QML 一律不写 font.family、靠继承拿。
    // QML 的 font 值类型只有单值 family，逗号列表实测不生效；而 Qt 对 Han 的系统回退是 SimSun
    // （实测），不在 C++ 侧显式给第二族，界面上的中文就掉宋体。机器上没有本族就去装
    // （Qt 会掉到 Tahoma，那是环境问题，代码不替它兜）。
    // tests/tst_visualfoundation.qml 与 tst_uifont 各有一条断言盯着这件事。
    //
    // 写 Segoe UI Variable 而不是契约原文的 Segoe UI Variable Text：后者是可变字体的实例名，
    // Qt 6.8 匹配不到（实测掉 Tahoma），总族名能匹配，实体 Regular / Semibold / Bold 三档都在。
    readonly property string fontFamilyUi: "Segoe UI Variable"

    // 图标字体同样不回退：Win10 只有 Segoe MDL2 Assets，没有 Segoe Fluent Icons，
    // 那是环境缺字体，装上即可（两者共用同一批码点，装上哪个都能出字形）。
    readonly property string fontFamilyIcon: "Segoe Fluent Icons"

    // 路径与命令用等宽族。设了单族就丢了应用默认字体的多族列表，所以等宽行里的中文
    // 仍走 Qt 的 Han 回退（SimSun）——已知且接受，见 docs/design/ui.md「字体」。
    readonly property string fontFamilyMono: "Cascadia Mono"

    // 启动体检用，不参与选族。隐藏的 Text 不挂到场景也能解析出 fontInfo.family——
    // 那是 Qt 的匹配结果，跟请求的族名一比就知道系统里到底有没有：
    // 匹配不到时 Qt 会静默换成别的族（界面掉进 Tahoma、图标变豆腐块），画面上看不出原因。
    readonly property Text probeUiFont: Text {
        text: "Aa"
        font.family: fontFamilyUi
    }
    readonly property Text probeIconFont: Text {
        text: iconCheck
        font.family: fontFamilyIcon
    }
    readonly property Text probeMonoFont: Text {
        text: "Aa"
        font.family: fontFamilyMono
    }
    // 保底字体：有字体库的 Windows 上一定在（Tahoma 从 NT 4 起就是系统字体）。
    // 连它都解析不出来，说明这是个没有字体库的环境（-platform offscreen、精简 CI 镜像），
    // 那不是"缺字体"，体检要跳过——否则 Qt.quit() 会掐死测试进程，而退出码 0 让 ctest 显示成通过。
    readonly property Text probeBaselineFont: Text {
        text: "Aa"
        font.family: "Tahoma"
    }
    readonly property bool fontsAvailable: probeBaselineFont.fontInfo.family === "Tahoma"

    Component.onCompleted: {
        if (!fontsAvailable)
            return

        var missing = []
        if (probeUiFont.fontInfo.family !== fontFamilyUi)
            missing.push(fontFamilyUi + "（Qt 实际匹配到 " + probeUiFont.fontInfo.family + "）")
        if (probeIconFont.fontInfo.family !== fontFamilyIcon)
            missing.push(fontFamilyIcon + "（Qt 实际匹配到 " + probeIconFont.fontInfo.family + "）")
        if (probeMonoFont.fontInfo.family !== fontFamilyMono)
            missing.push(fontFamilyMono + "（Qt 实际匹配到 " + probeMonoFont.fontInfo.family + "）")
        if (missing.length > 0) {
            console.error("OctoGrab: 缺少字体族 " + missing.join("、") + "。装上再启动，本程序不做字体回退。")
            Qt.quit()
        }
    }

    readonly property var fontFeaturesTabular: ({ "tnum": 1 })

    // ---- 图标字形 ----

    // Segoe Fluent Icons 沿用了 Segoe MDL2 Assets 的码点，所以 Win10 回退过去字形不缺。
    readonly property string iconCheck: "\ue73e"
    readonly property string iconChevronDown: "\ue70d"
    // 子菜单箭头（票 22）：E76C 两族都收，字形经样张人审（右向尖角，与 E70D 同族形状）。
    readonly property string iconChevronRight: "\ue76c"
    readonly property string iconPlay: "\ue768"
    // 排序（v0.3 票 01）：E8CB 两族字体栅格化比对确认是上下箭头（qt-qml-visual-traps 实测清单）。
    readonly property string iconSort: "\ue8cb"
    readonly property string iconFolder: "\ue838"
    readonly property string iconDelete: "\ue74d"
    // 票 07 起用：设置入口（工具条右端）与环境检测的缺项标记。
    // 码点经两族图标字体栅格化比对验过字形（2026-11-05）：初版 E777 / E9CE 画出来是逆时针
    // 环形箭头与圆圈问号，齿轮是 E713、警告三角是 E7BA。钉死断言在 tst_visualfoundation.qml。
    readonly property string iconSettings: "\ue713"
    readonly property string iconWarning: "\ue7ba"
    // Smart Mode 灯泡（v0.3 票 03）：E82F 两族栅格化比对确认是灯泡（2026-12-10）。
    readonly property string iconLightbulb: "\ue82f"
    // 行内暂停/取消（v0.3 票 09）：E769 暂停（与 E768 播放同族）、E711 取消（×）。
    // 码点经两族图标字体栅格化比对验过字形（2026-12-11），钉死在 tst_visualfoundation.qml。
    readonly property string iconPause: "\ue769"
    readonly property string iconCancel: "\ue711"
    readonly property string iconMore: "\ue712"
    // 合集视图切换（v0.6 票 07）：E80A 九宫格、E8FD 带点列表，两族栅格化比对确认字形
    // （2026-12-27，build/probe/icons.png），钉死断言在 tst_visualfoundation.qml。
    readonly property string iconGrid: "\ue80a"
    readonly property string iconList: "\ue8fd"

    // ---- 字号五档 / 字重两档 / 行高 ----

    readonly property int fontSizeMeta: 12
    readonly property int fontSizeBody: 14
    readonly property int fontSizeSection: 16
    readonly property int fontSizePageTitle: 20
    readonly property int fontSizeDisplay: 24

    readonly property int fontWeightRegular: 400
    // YaHei UI 只有 Regular 与 Bold 两档实体字重，请求 600 会匹配到实体 Bold（不是合成粗体）；
    // 合成只发生在请求 500 这类没有对应字面的档位上，12–14px 中文会糊，所以不取 500/700 之间。
    readonly property int fontWeightSemibold: 600

    readonly property int lineHeightMeta: 16
    readonly property int lineHeightBody: 20
    readonly property int lineHeightSection: 24
    readonly property int lineHeightPageTitle: 28
    readonly property int lineHeightDisplay: 32

    // ---- 间距六档 / 圆角四档 / 边框 ----

    readonly property int space1: 4
    readonly property int space2: 8
    readonly property int space3: 12
    readonly property int space4: 16
    readonly property int space5: 24
    readonly property int space6: 32

    readonly property int radiusSm: 4
    readonly property int radiusMd: 6
    readonly property int radiusLg: 8
    // Rectangle 会把 radius 夹到短边一半，给个大值即可当"全圆"用（状态圆点）。
    readonly property int radiusFull: 999

    readonly property int borderWidth: 1
    readonly property int focusRingWidth: 2
    readonly property int focusRingOffset: 2
    // 选中的 tab 下沿那条指示条。与焦点环同宽不是巧合：都是"2px 的强调线"，
    // 但语义不同（一个说"这是当前分类"，一个说"焦点在这"），所以单立一个档。
    readonly property int tabIndicatorThickness: 2

    // ---- 控件尺寸 ----

    readonly property int controlHeight: 32
    readonly property int controlImplicitWidth: 200
    readonly property int indicatorSize: 16
    readonly property int indicatorDashThickness: 2
    readonly property int trackHeight: 4
    readonly property int scrollBarThickness: 16
    // Smart Mode 开关（v0.3 票 03）：轨道 40×20、拇指 16（上下各 2 内缩，由差值算出）。
    readonly property int switchTrackWidth: 40
    readonly property int switchTrackHeight: 20
    readonly property int switchThumbSize: 16

    // 命中区下限：视觉尺寸可以更小，命中区不许缩。
    readonly property int hitAreaIcon: 24
    readonly property int hitAreaToolbar: 32

    // ---- 条目行与缩略图 ----
    //
    // ui.md「条目行的密度」的基准值：单档，不做舒适 / 紧凑开关。
    // 这三个不是间距档（space.1..6 管 padding 与 spacing），是组件尺寸，跟控件高度 32 同类。
    readonly property int entryRowHeight: 64
    readonly property int thumbnailWidth: 96
    readonly property int thumbnailHeight: 54
    // 进度压在缩略图下沿的 overlay 厚度，契约写死 3px。
    readonly property int thumbnailProgressThickness: 3
    // 合集封面卡片（v0.6 票 07）：封面铺满卡宽 16:9，标题单行省略、计数独占一行。
    // 卡宽 224 + 网格间隙 16 = 单元格 240：窄窗 640 扣左右 space4 剩 608 落两列，
    // 1280 扣 margins 剩 1248 落五列（列数 = floor(宽 / cellWidth)，末列间隙也占位）。
    // 高 = 封面 + space2 + 标题行 + space1 + 计数行 + space3 底留白。
    readonly property int collectionCardWidth: 224
    readonly property int collectionCardCoverHeight: 126
    readonly property int collectionCardHeight: collectionCardCoverHeight + space2
                                                + lineHeightBody + space1 + lineHeightMeta + space3
    readonly property int collectionGridGap: space4
    // 元数据数值列的固定列宽。ui.md 屏幕骨架 5：超宽屏上的扫读靠固定列位右对齐，不靠居中。
    readonly property int metadataColumnWidth: 64
    // 帧率列（v0.3 票 01）：最坏「240fps」12px 等宽数字约 40，留 4 余量。
    // 空值仍占位（缺字段整段省略但列位不缩），与大小/分辨率列同一条对齐政策。
    readonly property int fpsColumnWidth: 44
    // 出处列的固定列宽。徽章簇钉在行右端，出处徽章若随后端名取自然宽，名字长短会把
    // 已处理徽章与数值列逐行推着走（2026-11-12 真窗口复审抓到：yt-dlp 行与 douyin 行差 73px）。
    // 按最坏内容实测预留（12px 字）：wx_channels_download 124 + 芯片两侧 padding 16
    // + 箭头间距 4 + 箭头 12 + 徽章间距 4 + 水印徽章（字 36 + padding 16）= 212。
    // 后端名是上游项目名，集合由适配器固定；加新后端时重测这一档。
    readonly property int provenanceColumnWidth: 212

    // 保存位置路径组的可读下限（v0.2 票 01 真窗口验收抓到：收缩分配会把无下限的
    // fillWidth 路径盒饿成一条缝）。120 保证中间省略后还读得出盘符与尾段。
    readonly property int toolbarSelectMinWidth: 120

    // 类型/档位/格式三颗下拉自 v0.3 票 02 起内联文字式（反转 2026-11-29 定型的 88 统一
    // 固定宽盒子政策，对齐 4KVD+）；2026-12-13 用户定案改统一取最宽候选宽：短值自然宽
    // 把盒子饿窄、余量全堆去保存位置组，再分配回三颗「刚刚够」——宽 = 三颗最宽候选文字
    // + 内联内衬，不随选择跳动；多出的宽是值与箭头之间的空档，箭头钉盒内右缘
    // （三轮定案反转二轮「紧跟值文字」）。余量归空位 spacer、收缩先让保存位置。
    // 量字体与 ComboBox 盒面同款（14px regular、等宽数字、中英混排合并）；族不写、
    // 继承应用默认字体（与 QML Text 同一个分工）。
    readonly property FontMetrics toolbarSelectMetrics: FontMetrics {
        font.pixelSize: fontSizeBody
        font.weight: fontWeightRegular
        font.contextFontMerging: true
        font.features: fontFeaturesTabular
    }
    // labelGroups = 三颗下拉的候选文案集合（类型 / 档位 / 格式容器与音频）。
    // 内衬按 ComboBox inline 那一档取：左 space1 + 右（space1 + 箭头槽 + space1）；
    // FormatSelect 内衬比它窄一点，多出的几像素同样是尾部点击区。
    // 下限取弹层可读下限（2026-12-13 二轮反馈：盒 84 弹层 100 宽窄割裂）——
    // 盒宽不低于 100 时弹层 max(盒宽,100) 恰等于盒宽，盒与弹层同宽。
    function toolbarSelectWidth(labelGroups) {
        let widest = 0
        for (let g = 0; g < labelGroups.length; ++g) {
            const group = labelGroups[g]
            for (let i = 0; i < group.length; ++i)
                widest = Math.max(widest, toolbarSelectMetrics.advanceWidth(group[i]))
        }
        return Math.max(Math.ceil(widest) + space1 * 3 + indicatorSize, selectPopupMinWidth)
    }

    // 就地弹层（ComboBox 弹层 / 格式菜单）的可读下限：盒宽比它窄时弹层不跟着缩。
    // 按格式菜单最坏项实测（14px 字）：子菜单父项「封装格式」56 + 左 8 + 右箭头槽 28 +
    // 弹层内 padding 8 = 100；可勾项「保持原样」56 + 勾槽 24 + 右 8 + 8 = 96，取 100。
    // 保存位置弹层不走这一档（它的内容是路径与两条动作，铺满盒子是票 19 定案）。
    readonly property int selectPopupMinWidth: 100

    // ---- 动效 ----

    readonly property int durationFast: 120
    readonly property int durationBase: 180
    readonly property int durationSlow: 240
    readonly property var easingBezier: [0.2, 0, 0, 1]
    // 按压只缩 contentItem 与 background 两个子项、对话框进场从这档起。
    // 两档不一样大是有原因的：感知阈值按像素算不按百分比算。400px 宽的对话框缩 2% 是
    // 8px 位移，看得见；32px 高的按钮缩 2% 只有 0.64px，看不见——首版取 0.98 就是
    // 这么变成"没有动画"的。按钮取 0.96（52×32 → 约 49.9×30.7，1.3px 位移）才过阈值。
    readonly property real pressScale: 0.96
    readonly property real dialogEnterScale: 0.98

    // ---- 底、字、边框 ----
    //
    // 8 位十六进制在这里必须按 Qt 的 #AARRGGBB 写；ui.md 抄的是 Primer/CSS 的 #RRGGBBAA，
    // 直接粘过来会把 alpha 当红通道（"#d1d9e0b3" 在 Qt 里是 alpha=0xd1 的 #d9e0b3 黄绿）。
    // 行尾注释是 ui.md 里的原值，两边跑偏时照着对。

    // 纯透明单独给一个 token：Qt.transparent 实测给出不透明黑（alpha=1），不能用。
    readonly property color transparent: Qt.rgba(0, 0, 0, 0)

    readonly property color canvasDefault: dark ? "#0d1117" : "#ffffff"
    readonly property color canvasSubtle: dark ? "#151b23" : "#f6f8fa"
    readonly property color canvasInset: dark ? "#010409" : "#f6f8fa"
    readonly property color fgDefault: dark ? "#f0f6fc" : "#1f2328"
    readonly property color fgMuted: dark ? "#9198a1" : "#59636e"
    readonly property color fgDisabled: dark ? "#656c76" : "#818b98"
    readonly property color fgOnEmphasis: dark ? "#ffffff" : "#ffffff"
    readonly property color borderDefault: dark ? "#3d444d" : "#d1d9e0"
    readonly property color borderMuted: dark ? "#b33d444d" : "#b3d1d9e0" // #3d444db3 / #d1d9e0b3
    readonly property color borderTransparent: dark ? "#00000000" : "#00ffffff" // #00000000 / #ffffff00

    // ---- 交互强调 ----

    readonly property color accentFg: dark ? "#4493f8" : "#0969da"
    readonly property color accentEmphasis: dark ? "#1f6feb" : "#0969da"
    readonly property color accentMuted: dark ? "#1a388bfd" : "#ddf4ff" // #388bfd1a

    // ---- 状态色 ----

    readonly property color successFg: dark ? "#3fb950" : "#1a7f37"
    readonly property color successMuted: dark ? "#262ea043" : "#dafbe1" // #2ea04326
    readonly property color dangerFg: dark ? "#f85149" : "#d1242f"
    readonly property color dangerMuted: dark ? "#1af85149" : "#ffebe9" // #f851491a
    readonly property color severeFg: dark ? "#db6d28" : "#bc4c00"
    readonly property color severeMuted: dark ? "#1adb6d28" : "#fff1e5" // #db6d281a
    readonly property color attentionFg: dark ? "#d29922" : "#9a6700"
    readonly property color doneFg: dark ? "#ab7df8" : "#8250df"
    readonly property color doneMuted: dark ? "#26ab7df8" : "#fbefff" // #ab7df826
    readonly property color neutralEmphasis: dark ? "#656c76" : "#59636e"
    readonly property color neutralMuted: dark ? "#33656c76" : "#1f818b98" // #656c7633 / #818b981f

    // ---- 按钮态 ----

    readonly property color buttonDefaultBg: dark ? "#212830" : "#f6f8fa"
    readonly property color buttonDefaultBgHover: dark ? "#262c36" : "#eff2f5"
    readonly property color buttonDefaultBgActive: dark ? "#2a313c" : "#e6eaef"
    readonly property color buttonDefaultFg: dark ? "#f0f6fc" : "#25292e"
    readonly property color buttonDefaultBorder: dark ? "#3d444d" : "#d1d9e0"
    readonly property color buttonInvisibleBgHover: dark ? "#33656c76" : "#1a818b98" // #656c7633 / #818b981a
    readonly property color buttonInvisibleBgActive: dark ? "#40656c76" : "#26818b98" // #656c7640 / #818b9826

    // 主按钮不取 Primer 的绿色 button-primary，一律由 accent.emphasis 派生（ui.md「偏离与新增」）。
    // 浅色越按越深；深色原写 Qt.lighter 提亮，实测 lighter 走 HSV、V 一封顶就掉饱和，1.25/1.4 会把
    // 按压底冲成 #6ca5ff/#ff9f9b 那种浅蓝，白字对比度只剩 2.48/1.97（票 10 复测实测）。
    // 深色改显式给向白的固定比例混合值：hover 白字 3.83:1、active 3.23:1，仍在填充按钮对比度档内。
    readonly property color buttonPrimaryBg: accentEmphasis
    readonly property color buttonPrimaryBgHover: dark ? "#3a80ed" : Qt.darker(accentEmphasis, 1.15)
    readonly property color buttonPrimaryBgActive: dark ? "#508fef" : Qt.darker(accentEmphasis, 1.3)
    readonly property color buttonPrimaryFg: fgOnEmphasis

    // 危险按钮两态与浅色同向用 darker：红在深色底上本就亮（rest 对白字 3.33:1），提亮只会掉对比度，
    // 所以深色不走 lighter 特例。hover 4.30:1、active 5.17:1。
    readonly property color buttonDangerBg: dangerFg
    readonly property color buttonDangerBgHover: Qt.darker(dangerFg, 1.15)
    readonly property color buttonDangerBgActive: Qt.darker(dangerFg, 1.3)
    readonly property color buttonDangerFg: fgOnEmphasis

    // Switch 开态绿（v0.3 票 03，对齐 4KVD+ 的绿开关）：取 Primer button-primary 的绿值，
    // 但语义是状态显示（「开着」）不是动作按钮——主按钮避绿的理由（与状态绿抢注意力）在这里
    // 不成立：开关的绿本身就是「开」状态。白拇指对轨道三态都不低于 3:1
    //（浅 rest 4.51 / 深 rest 4.64、hover 3.37、active 3.21），tst_visualfoundation 盯着。
    // 深色 hover/active 显式给值（向白混合），不用 Qt.lighter——与主按钮同一条理由。
    readonly property color switchOnBg: dark ? "#238636" : "#1f883d"
    readonly property color switchOnBgHover: dark ? "#2ea043" : Qt.darker(switchOnBg, 1.15)
    readonly property color switchOnBgActive: dark ? "#2da44e" : Qt.darker(switchOnBg, 1.3)

    // 禁用态一律降到 fg.disabled（填充型换底，非填充型只换字色）。
    readonly property color buttonBgDisabled: fgDisabled

    // ---- 条目行与缩略图 ----

    readonly property color rowHover: dark ? "#33656c76" : "#1a818b98" // #656c7633 / #818b981a
    readonly property color thumbnailScrim: dark ? "#b3000000" : "#99000000" // #000000b3 / #00000099

    // ---- 遮罩 ----

    // 模态对话框背后那一层。与 thumbnailScrim 同值：都是压在内容上的黑遮罩。
    // ui.md 记的是 [本项目新增]——Primer 的 overlayColor-backdrop 取不到时按已实测的同族值定的。
    readonly property color overlayBackdrop: dark ? "#b3000000" : "#99000000" // #000000b3 / #00000099
}

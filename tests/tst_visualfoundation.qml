import QtQuick
import QtTest
import OctoGrab.UI

// 视觉契约里机器可查的部分：一条断言对 docs/design/ui.md 的一条判据。
// 眼睛看的部分（六控件 × 浅/深 × 五态铺开截图）在 gallery/preview.qml。
//
// 跑真平台，不跑 offscreen：offscreen 既不认 setColorScheme 覆盖（深色那半边验不到），
// 也没有字体库（字体族与 tnum 验不到）。代价是 ctest 时会闪一个测试窗口。
TestCase {
    id: testCase
    name: "visualfoundation"
    // TestCase 默认把自己藏起来（when 只管跑不跑、不管可见性）；visible 读回的是有效可见性，
    // 要断言控件真上屏的样子就得显式可见 + 等窗口真显（与样张页的 windowShown 同款）。
    visible: true
    when: windowShown

    // 用解析窗公开的会话接口走一次真实 ListView 委托和确认按钮。
    Component {
        id: previewFixture
        ResolveWindow {
            width: 640
            height: 480
            session: QtObject {
                signal resolveWindowRaiseRequested()
                property string batchSearchText: ""
                property bool resolveWindowVisible: true
                property string resolveWindowTitle: "下载预览"
                property bool groupedPreview: true
                property bool smartMode: false
                property bool resolving: false
                property bool resolveAllProcessed: false
                property string resolveFailureReason: ""
                property var mediaTypeLabels: ["视频"]
                property var mediaTypeReasons: [""]
                property int mediaTypeIndex: 0
                property var qualityTierLabels: ["1080p"]
                property var qualityReasons: [""]
                property var qualityTierDetails: [""]
                property bool qualityTierDetailsEnhanced: false
                property int qualityTierIndex: 0
                property var formatContainerLabels: ["MP4"]
                property var formatCodecLabels: ["AVC"]
                property var formatAudioLabels: ["MP3"]
                property int formatContainerIndex: 0
                property int formatCodecIndex: 0
                property int formatAudioIndex: 0
                property bool formatAudioMode: false
                property string formatSummary: "MP4"
                property bool formatEnabled: true
                property bool subtitleSelectVisible: true
                property var subtitleLanguages: ["en"]
                property var subtitleMenuLabels: ["英语"]
                property var subtitleSelection: []
                property string subtitleSummary: "不下载"
                property string libraryDirectory: "D:/Video"
                property bool selectionBarVisible: true
                property bool allVisibleSelected: true
                property bool someVisibleSelected: true
                property int selectedCount: 3
                property var spacePreview: ({ text: "预计峰值 3 GB · 可用 2 GB · 1 项大小未知", insufficient: true })
                property int selectableRowCount: 3
                property int selectedDirectCount: 1
                property int submissions: 0
                property int pastes: 0
                property int retried: -1
                property bool cleared: false
                property string notice: ""
                function pasteAndResolve() { ++pastes; return notice.length === 0 }
                function setBatchSearchText(text) { batchSearchText = text }
                function retrySource(group) { retried = group }
                function clearPreview() { cleared = true }
                function downloadSelected() { ++submissions }
                function hideResolveWindow() { resolveWindowVisible = false }
                property ListModel batchEntries: ListModel {
                    ListElement {
                        groupHeader: true; groupExpanded: true; groupCheckState: 2
                        title: "example.org"; previewStatus: "解析出 2 条"; failureReason: ""
                    }
                    ListElement {
                        groupHeader: false; title: "视频"; author: "作者"; durationText: "1:00"
                        sizeText: ""; resolutionText: ""; fpsText: ""; thumbnailUrl: ""
                        downloadState: "pending"; downloadProgress: -1; speedText: ""
                        backendName: "yt-dlp"; watermarkFree: true; backendChoices: []
                        backendChoiceIndex: 0; selectable: true; selected: true; previewStatus: ""
                    }
                    ListElement {
                        groupHeader: true; sourceGroup: 4; groupExpanded: true; groupCheckState: -1
                        title: "broken"; previewStatus: "解析失败"; failureReason: "失败"
                    }
                }
            }
        }
    }

    function test_spaceWarningAllowsChangingSelectionAndSubmitting() {
        const preview = createTemporaryObject(previewFixture, testCase)
        tryVerify(() => preview.visible)
        const hint = findChild(preview.contentItem, "spacePreview")
        verify(hint && hint.visible)
        verify(hint.text.includes("大小未知") && hint.text.includes("调整选择"))
        verify(hint.contentWidth <= hint.width)
        const submit = findChild(preview.contentItem, "downloadSelected")
        verify(submit.enabled)
        preview.session.spacePreview = { text: "预计峰值 1 GB · 可用 2 GB", insufficient: false }
        compare(hint.text, "预计峰值 1 GB · 可用 2 GB")
        mouseClick(submit)
        compare(preview.session.submissions, 1)
        preview.session.spacePreview = { text: "", insufficient: false }
        verify(!hint.visible)
        preview.close()
    }

    function test_groupedPreviewRequiresConfirmation() {
        const preview = createTemporaryObject(previewFixture, testCase)
        verify(preview)
        tryVerify(() => preview.visible)
        const summary = findChild(preview.contentItem, "selectionSummary")
        verify(summary)
        compare(summary.text, "预计入队 2 条 · 直投 1 个任务（视频数量未知）")
        const submit = findChild(preview.contentItem, "downloadSelected")
        verify(submit)
        tryVerify(() => submit.visible && submit.width > 0)
        compare(preview.session.submissions, 0)
        mouseClick(submit)
        compare(preview.session.submissions, 1)
        preview.close()
    }

    function test_previewShowsPasteFailureInPlace() {
        const preview = createTemporaryObject(previewFixture, testCase)
        const paste = findChild(preview.contentItem, "appendLinks")
        preview.session.notice = "剪贴板里没有链接。先复制一条视频链接再点。"
        mouseClick(paste)
        const hint = findChild(preview.contentItem, "pasteFailure")
        verify(hint && hint.visible)
        compare(hint.text, preview.session.notice)
        preview.session.notice = ""
        mouseClick(paste)
        verify(!hint.visible)
        preview.close()
    }

    function test_backgroundPreviewKeepsResultWithoutOpeningWindow() {
        const preview = createTemporaryObject(previewFixture, testCase, {hostWindow: {visible: false}})
        const session = preview.session
        session.resolveWindowRaiseRequested()
        verify(!preview.visible)
        verify(!session.resolveWindowVisible)
        verify(!session.cleared)
        compare(session.selectedCount, 3)
        preview.hostWindow = null
        session.resolveWindowVisible = true
        session.resolveWindowRaiseRequested()
        tryCompare(preview, "visible", true)
        preview.close()
    }

    function test_previewReopensAndRespectsPasteFocus() {
        const preview = createTemporaryObject(previewFixture, testCase)
        const session = preview.session
        session.resolving = true
        tryCompare(preview, "visible", true)
        const paste = findChild(preview.contentItem, "appendLinks")
        verify(paste)
        mouseClick(paste)
        compare(session.pastes, 1)
        preview.close()
        tryCompare(session, "resolveWindowVisible", false)
        session.resolveWindowVisible = true
        session.resolveWindowRaiseRequested()
        tryCompare(preview, "active", true)
        keyClick(Qt.Key_V, Qt.ControlModifier)
        tryCompare(session, "pastes", 2)
        const search = findChild(preview.contentItem, "batchSearch")
        mouseClick(search)
        tryCompare(search, "activeFocus", true)
        keyClick(Qt.Key_V, Qt.ControlModifier)
        compare(session.pastes, 2)
        mouseClick(findChild(preview.contentItem, "retrySource"))
        compare(session.retried, 4)
        mouseClick(findChild(preview.contentItem, "clearPreview"))
        verify(session.cleared)
        preview.close()
    }

    // ---- 被测控件 ----
    Button { id: buttonPrimary; text: "下载"; role: Button.Primary }
    Button { id: buttonGhost; text: "重试"; role: Button.Ghost }
    Button { id: buttonDanger; text: "删除"; role: Button.Danger }
    Button { id: buttonIconOnly }
    TextField { id: textField }
    ComboBox { id: comboBox; model: ListModel { ListElement { text: "1080p · 245 MB" } } }
    CheckBox { id: checkBox; text: "已勾选"; checked: true }
    IconButton { id: iconButtonDemo; glyph: Theme.iconCheck }
    Component {
        id: drawerFixture
        WebDrawer {
            width: 1000
            height: 560
            property bool moved: false
            panel: Item { property int selection: 0 }
            onOpenRequested: expand()
            onRevealChanged: if (reveal > 0 && reveal < 1) moved = true
        }
    }

    function test_web_drawer_motion_and_session() {
        const drawer = createTemporaryObject(drawerFixture, testCase)
        const toggle = findChild(drawer, "webToggle")
        compare(toggle.width, Theme.hitAreaToolbar)
        compare(toggle.height, Theme.hitAreaToolbar)
        verify(!drawer.showing && !drawer.item)
        mouseClick(toggle)
        tryCompare(drawer, "reveal", 1)
        verify(drawer.moved)
        const pane = drawer.item
        pane.selection = 3
        const position = pane.mapToItem(drawer, 0, 0)
        compare(position.x + pane.width, drawer.width)
        drawer.moved = false
        mouseClick(toggle)
        verify(drawer.showing)
        tryCompare(drawer, "showing", false)
        verify(drawer.moved)
        compare(drawer.item, pane)
        drawer.expand()
        tryCompare(drawer, "reveal", 1)
        compare(drawer.item.selection, 3)
        drawer.endSession()
        tryVerify(() => !drawer.item && !drawer.showing)
    }
    ProgressBar { id: progressBar; value: 0.35 }
    ScrollBar { id: scrollBar; orientation: Qt.Vertical; size: 0.4; position: 0.2; policy: ScrollBar.AlwaysOn }

    // 票 04 的两个基础层控件。Menu 是弹出层，不开就不上屏，声明在这里只为了断言它的底与项。
    Menu { id: menu }
    MenuItem { id: menuItemRest; text: "douyin-downloader" }
    MenuItem { id: menuItemChecked; text: "yt-dlp"; checkable: true; checked: true }
    MenuItem { id: menuItemDisabled; text: "wx_channels_download"; enabled: false }

    // v0.2 票 02：NavItem（设置窗左栏竖向导航行）。持久选中是基础层新形状，
    // treatment 照 MenuItem checked：accentMuted 底 + accentFg 半粗。
    // 摆 y=800 空区横向排开：悬停门要真鼠标逐格移上去（真控件 hovered 只读）。
    NavItem { id: navItemRest; text: "常规"; x: 0; y: 800; width: 160; property int clicks: 0; onClicked: clicks++ }
    NavItem { id: navItemChecked; text: "yt-dlp"; x: 170; y: 800; width: 160; checked: true; property int clicks: 0; onClicked: clicks++ }
    NavItem { id: navItemDisabled; text: "dtk"; x: 340; y: 800; width: 160; enabled: false }

    // v0.3 票 03：Switch（Smart Mode 开关，基础层新形状）。摆 y=850 空区，
    // 与 NavItem 同一理由：真控件 hovered 只读，悬停那半归样张与真窗口。
    Switch { id: smartSwitch; text: "智能模式"; checked: true; x: 0; y: 850 }

    // 对话框进出 Transition 的断言对象：slow 档不许再当死 token（只有定义与断言、零控件用）。
    Dialog { id: dialogDemo; title: "删除这条？" }

    // 票 19 的两个新类型：ToolTip（基础层，弹出层底）与 SaveLocationPath（工具条可点路径）。
    ToolTip { id: toolTipDemo; text: "点击更换保存目录" }

    QtObject {
        id: fakeSession
        property string libraryDirectory: "C:/Users/test/Videos/OctoGrab"
    }
    SaveLocationPath { id: savePath; session: fakeSession; width: 300 }

    // 票 22 的两个新形状：FormatSelect（格式下拉，两维子菜单）与 MenuItem 的子菜单箭头。
    // 喂假数据就能画（与 TierSelect 同一个分工：labels/下标从外面来，选择以信号递出去）。
    FormatSelect {
        id: formatSelect
        containerLabels: ["保持原样", "MP4", "MKV"]
        codecLabels: ["跟随源", "H.264", "H.265"]
        containerIndex: 0
        codecIndex: 0
        summary: "保持原样"
    }
    // 子菜单夹具：子 Menu 是父 Menu 的直接子项（contentData 会用 delegate 包一个
    // MenuItem 并挂 subMenu），父项文字取自子菜单 title。
    Menu {
        id: submenuHost
        Menu {
            title: "封装格式"
            MenuItem { text: "MP4"; checkable: true; checked: true }
        }
    }
    SignalSpy {
        id: containerChoiceSpy
        target: formatSelect
        signalName: "containerChosen"
    }
    SignalSpy {
        id: audioChoiceSpy
        target: formatSelect
        signalName: "audioChosen"
    }

    // 转换两态的行（票 22）：等待转换 / 转换中 x% / 转换中…（探不到时长）。
    EntryRow {
        id: convertRowWaiting
        y: Theme.entryRowHeight * 3
        width: 900
        downloadState: "waitingConvert"
        title: "等待转换的条目"
        author: "作者"
    }
    EntryRow {
        id: convertRowPercent
        y: Theme.entryRowHeight * 4
        width: 900
        downloadState: "converting"
        progress: 0.42
        title: "转换中的条目"
        author: "作者"
    }
    EntryRow {
        id: convertRowIndeterminate
        y: Theme.entryRowHeight * 5
        width: 900
        downloadState: "converting"
        progress: -1
        title: "探不到时长的条目"
        author: "作者"
    }

    // v0.3 票 09：行内暂停/恢复/取消三形——下载中（支持）/ 下载中（后端不支持，两钮灰掉）/
    // 已暂停（进度冻结 + 恢复主按钮 + 取消）。摆右外侧空区，点击落得到自己身上。
    EntryRow {
        id: pauseRowSupported
        x: 1200
        y: Theme.entryRowHeight * 2
        width: 900
        downloadState: "downloading"
        progress: 0.4
        speedText: "1.2 MB/s"
        pauseSupported: true
        title: "下载中的条目"
        author: "作者"
    }
    EntryRow {
        id: pauseRowUnsupported
        x: 1200
        y: Theme.entryRowHeight * 3
        width: 900
        downloadState: "downloading"
        progress: 0.4
        speedText: "800 KB/s"
        pauseSupported: false
        title: "不支持暂停的后端"
        author: "作者"
    }
    EntryRow {
        id: pausedRow
        x: 1200
        y: Theme.entryRowHeight * 4
        width: 900
        downloadState: "paused"
        progress: 0.42
        pauseSupported: true
        title: "已暂停的条目"
        author: "作者"
    }
    SignalSpy { id: pauseSpy; target: pauseRowSupported; signalName: "pauseClicked" }
    SignalSpy { id: cancelSpy; target: pauseRowSupported; signalName: "cancelClicked" }
    SignalSpy { id: resumeSpy; target: pausedRow; signalName: "resumeClicked" }
    SignalSpy { id: pausedCancelSpy; target: pausedRow; signalName: "cancelClicked" }
    SignalSpy { id: unsupportedPauseSpy; target: pauseRowUnsupported; signalName: "pauseClicked" }
    SignalSpy { id: unsupportedCancelSpy; target: pauseRowUnsupported; signalName: "cancelClicked" }

    // 票 23：dtk 卡的配置段（地址 + API key + 测试连接）与全灰档位下拉。
    BackendStatusCard {
        id: dtkCard
        width: 640
        backendName: "dtk"
        kindLabel: "专用后端 · 自托管服务"
        configKey: "dtk"
        addressText: "http://127.0.0.1:8000"
        apiKeyText: "test-key"
        stateKey: "untested"
        stateLabel: "未测试"
        stateTone: "muted"
        testLabel: "填好地址与 API key，点「测试连接」确认服务在跑。"
        testTone: "muted"
        canTest: true
        loginKey: "none"
    }
    SignalSpy { id: dtkTestSpy; target: dtkCard; signalName: "testConnectionClicked" }
    SignalSpy { id: dtkAddressSpy; target: dtkCard; signalName: "addressEdited" }
    // 路由到 dtk 时质量阶梯全灰：每一项都点不动，原因随项显示（票 06 既有机制）。
    TierSelect {
        id: dtkTierSelect
        labels: ["原始", "最高可用", "2160p", "1080p", "720p"]
        reasons: ["dtk 下载没有质量参数", "dtk 下载没有质量参数", "dtk 下载没有质量参数",
                  "dtk 下载没有质量参数", "dtk 下载没有质量参数"]
        selected: 1
    }

    // v0.3 票 04：增强附注（元数据与灰档原因同槽互斥）+ 弹层随最宽项撑开。
    TierSelect {
        id: ticket04TierSelect
        labels: ["原始", "最高可用", "4K", "1080p", "720p"]
        reasons: ["", "", "", "抖音最高到 1440p", ""]
        details: ["2160p · AV01 · 60fps · 约971 MB", "2160p · AV01 · 60fps · 约971 MB",
                  "2160p · AV01 · 60fps · 约971 MB", "抖音最高到 1440p",
                  "720p · AV01 · 60fps · 约129 MB"]
        selected: 1
        fitPopupToContent: true
    }

    // v0.3 票 05：字幕下拉（多语言勾选、勾不关菜单、摘要从外面喂）。
    SubtitleSelect {
        id: subtitleSelect
        labels: ["简体中文 (zh-CN)", "英语 (en)", "日语 (ja)"]
        checkedLanguages: [false, true, false]
        summary: "英语"
    }
    SignalSpy { id: subtitleToggleSpy; target: subtitleSelect; signalName: "languageToggled" }

    // 列位对齐（2026-11-12 真窗口复审）：徽章簇钉在行右端，出处列若取自然宽会被
    // 后端名长短推着走，已处理徽章与数值列逐行漂移。三条不同后端的库行同宽同左边界，
    // 列位必须逐一对上；中间那条数值列整段为空（缺字段整段省略），占位也不许缩。
    EntryRow {
        id: alignRowYt
        width: 900
        downloadState: "library"
        title: "Introducing SwitchX 3.0 | Beeble"
        author: "Beeble - VIDEO TO VFX"
        sizeText: "72.9 MB"
        resolutionText: "2160p"
        fpsText: "25fps"
        backendName: "yt-dlp"
        watermarkFree: true
    }
    EntryRow {
        id: alignRowDy
        y: Theme.entryRowHeight
        width: 900
        downloadState: "library"
        title: "差点忘了Google Vids也能生成视频"
        author: "秋裤"
        backendName: "douyin-downloader"
        watermarkFree: true
    }
    EntryRow {
        id: alignRowWx
        y: Theme.entryRowHeight * 2
        width: 900
        downloadState: "library"
        title: "Race Highlights | 2026 Sao Paulo Grand Prix"
        author: "FORMULA 1"
        sizeText: "158 MB"
        resolutionText: "1080p"
        fpsText: "60fps"
        backendName: "wx_channels_download"
        watermarkFree: true
    }
    // dtk 名短（票 23）：出处列宽按最坏内容预留，短名只改列内留白，徽章簇列位不许漂。
    EntryRow {
        id: alignRowDtk
        y: Theme.entryRowHeight * 3
        width: 900
        downloadState: "library"
        title: "抖音作品"
        author: "抖音作者"
        sizeText: "18.3 MB"
        resolutionText: "1080p"
        backendName: "dtk"
        watermarkFree: true
    }
    // 出处列的最坏内容：最长后端名 + 覆盖箭头 + 水印徽章，必须装得进列宽。
    ProvenanceBadge {
        id: alignBadgeWorst
        backendName: "wx_channels_download"
        watermarkFree: true
        choices: ["wx_channels_download", "yt-dlp"]
    }

    // 播放叠层（v0.3 票 01）：库行有、非库行没有；点击递 playClicked。
    // 摆在右外侧，不与别的样张行叠在一起（mouseClick 要落在它自己身上）。
    EntryRow {
        id: overlayRowLibrary
        x: 1200
        width: 900
        downloadState: "library"
        title: "有本地文件的库条目"
        author: "作者"
        fpsText: "25fps"
        backendName: "yt-dlp"
        watermarkFree: true
    }
    EntryRow {
        id: overlayRowPending
        x: 1200
        y: Theme.entryRowHeight
        width: 900
        downloadState: "pending"
        title: "还没下载的条目"
        author: "作者"
    }
    SignalSpy { id: recoverySpy; target: overlayRowPending; signalName: "recoveryClicked" }
    SignalSpy { id: overlayPlaySpy; target: overlayRowLibrary; signalName: "playClicked" }

    // ---- v0.6 票 07：合集封面卡片 ----
    // 无封面（source 空）停骨架；长标题单行省略。领域数据纯属性注入，照 CollectionRow 先例。
    CollectionCard {
        id: coverCard
        y: Theme.entryRowHeight * 6
        width: Theme.collectionCardWidth
        title: "Never Gonna Give You Up"
        count: 3
        coverSource: ""
    }
    CollectionCard {
        id: longTitleCard
        x: Theme.collectionCardWidth + Theme.space4
        y: Theme.entryRowHeight * 6
        width: Theme.collectionCardWidth
        title: "一个非常非常长的合集标题，单行放不下，必须按主题契约在卡片右缘省略而不是溢出或换行"
        count: 12
        coverSource: ""
    }
    SignalSpy { id: cardOpenSpy; target: coverCard; signalName: "opened" }

    Item { id: ringTarget; width: 100; height: Theme.controlHeight }
    FocusRing { id: ring; anchors.fill: ringTarget; cornerRadius: Theme.radiusMd }

    // 五态直接在标准底上驱动：ControlSurface 的 hovered / pressed / focused 都是可写的，
    // 而真控件上的 hovered 只读（只能靠真鼠标），所以状态机在这一层验最全。
    ControlSurface {
        id: surface
        width: 100
        height: Theme.controlHeight
        fill: Theme.canvasDefault
        fillHover: Theme.canvasSubtle
        fillActive: Theme.canvasInset
        edge: Theme.borderDefault
    }

    // 只用来问系统"这个族到底有没有"：fontInfo.family 给的是匹配结果，不是请求值。
    Text { id: uiFontProbe; visible: false; text: "Aa"; font.family: Theme.fontFamilyUi; font.pixelSize: Theme.fontSizeBody }
    Text { id: iconFontProbe; visible: false; text: Theme.iconCheck; font.family: Theme.fontFamilyIcon; font.pixelSize: Theme.fontSizeBody }

    // tnum 有没有生效：等宽字形下 1111 与 0000 同宽，比例字形下 1 比 0 窄。
    Text { id: onesProportional; visible: false; text: "1111"; font.family: Theme.fontFamilyUi; font.pixelSize: Theme.fontSizeBody }
    Text { id: zerosProportional; visible: false; text: "0000"; font.family: Theme.fontFamilyUi; font.pixelSize: Theme.fontSizeBody }
    Text { id: onesTabular; visible: false; text: "1111"; font.family: Theme.fontFamilyUi; font.pixelSize: Theme.fontSizeBody; font.features: Theme.fontFeaturesTabular }
    Text { id: zerosTabular; visible: false; text: "0000"; font.family: Theme.fontFamilyUi; font.pixelSize: Theme.fontSizeBody; font.features: Theme.fontFeaturesTabular }
    TextMetrics { id: onesProportionalMetrics; font: onesProportional.font; text: onesProportional.text }
    TextMetrics { id: zerosProportionalMetrics; font: zerosProportional.font; text: zerosProportional.text }
    TextMetrics { id: onesTabularMetrics; font: onesTabular.font; text: onesTabular.text }
    TextMetrics { id: zerosTabularMetrics; font: zerosTabular.font; text: zerosTabular.text }

    // 界面上的中文文本就是这个样子：不写 font.family，靠应用默认字体的多族列表继承
    // （src/app/fontsetup.cpp）。主族若不是 UI 族，说明 runner 没把基线设上，中文会掉 SimSun。
    Text {
        id: labelBody
        visible: false
        text: "条目标题"
        font.pixelSize: Theme.fontSizeBody
        font.contextFontMerging: true
        lineHeightMode: Text.FixedHeight
        lineHeight: Theme.lineHeightBody
    }

    // ui.md 颜色表逐行落地值：QML 属性名 / 浅色 / 深色。改契约就得改这里，跑偏当场红。
    readonly property var contractColors: [
        ["canvasDefault", "#ffffff", "#0d1117"],
        ["canvasSubtle", "#f6f8fa", "#151b23"],
        ["canvasInset", "#f6f8fa", "#010409"],
        ["fgDefault", "#1f2328", "#f0f6fc"],
        ["fgMuted", "#59636e", "#9198a1"],
        ["fgDisabled", "#818b98", "#656c76"],
        ["fgOnEmphasis", "#ffffff", "#ffffff"],
        ["borderDefault", "#d1d9e0", "#3d444d"],
        ["borderMuted", "#d1d9e0b3", "#3d444db3"],
        ["borderTransparent", "#ffffff00", "#00000000"],
        ["accentFg", "#0969da", "#4493f8"],
        ["accentEmphasis", "#0969da", "#1f6feb"],
        ["accentMuted", "#ddf4ff", "#388bfd1a"],
        ["successFg", "#1a7f37", "#3fb950"],
        ["successMuted", "#dafbe1", "#2ea04326"],
        ["dangerFg", "#d1242f", "#f85149"],
        ["dangerMuted", "#ffebe9", "#f851491a"],
        ["severeFg", "#bc4c00", "#db6d28"],
        ["severeMuted", "#fff1e5", "#db6d281a"],
        ["attentionFg", "#9a6700", "#d29922"],
        ["doneFg", "#8250df", "#ab7df8"],
        ["doneMuted", "#fbefff", "#ab7df826"],
        ["neutralEmphasis", "#59636e", "#656c76"],
        ["neutralMuted", "#818b981f", "#656c7633"],
        ["buttonDefaultBg", "#f6f8fa", "#212830"],
        ["buttonDefaultBgHover", "#eff2f5", "#262c36"],
        ["buttonDefaultBgActive", "#e6eaef", "#2a313c"],
        ["buttonDefaultFg", "#25292e", "#f0f6fc"],
        ["buttonDefaultBorder", "#d1d9e0", "#3d444d"],
        ["buttonInvisibleBgHover", "#818b981a", "#656c7633"],
        ["buttonInvisibleBgActive", "#818b9826", "#656c7640"],
        ["rowHover", "#818b981a", "#656c7633"],
        ["thumbnailScrim", "#00000099", "#000000b3"]
    ]

    // 亮度：只用来断言"浅色越按越暗、深色越按越亮"，不给界面用。
    function luminance(c) {
        return 0.2126 * c.r + 0.7152 * c.g + 0.0722 * c.b
    }

    // WCAG 相对亮度与白字对比度：填充按钮的字是 fg.onEmphasis（两套主题都是白），
    // 底色过浅时白字会糊。上面那个 luminance 不做 gamma 解码，只能比大小，不能算对比度。
    function linChannel(v) {
        return v <= 0.04045 ? v / 12.92 : Math.pow((v + 0.055) / 1.055, 2.4)
    }
    function contrastWithWhite(c) {
        var l = 0.2126 * linChannel(c.r) + 0.7152 * linChannel(c.g) + 0.0722 * linChannel(c.b)
        return 1.05 / (l + 0.05)
    }

    // ui.md 抄的是 Primer/CSS 的 #RRGGBBAA，Qt 的 8 位十六进制是 #AARRGGBB：
    // 断言前把契约里的字符串换序，两边才可比。
    function qtArgb(css) {
        return css.length === 9 ? "#" + css.substring(7, 9) + css.substring(1, 7) : css
    }

    // column：1 = 浅色，2 = 深色
    function checkColumn(column) {
        for (var i = 0; i < contractColors.length; ++i) {
            var row = contractColors[i]
            var actual = Theme[row[0]]
            verify(actual !== undefined, row[0] + " 在 Theme 里不存在")
            verify(Qt.colorEqual(actual, qtArgb(row[column])),
                   row[0] + " 应为 " + row[column] + "（Qt 写法 " + qtArgb(row[column]) + "），实为 " + actual)
        }
    }

    // 契约表逐行对上，浅/深两套都验。
    function test_color_tokens_match_contract() {
        Qt.styleHints.colorScheme = Qt.ColorScheme.Light
        compare(Theme.dark, false)
        checkColumn(1)

        Qt.styleHints.colorScheme = Qt.ColorScheme.Dark
        compare(Theme.dark, true)
        checkColumn(2)

        Qt.styleHints.colorScheme = Qt.ColorScheme.Unknown
    }

    // 切主题不重启即变色：colorScheme 一写，token 与控件上派生出来的颜色当场跟着变
    // （是活绑定，不是启动时算好的常量）。
    function test_scheme_switch_rebinds_live() {
        Qt.styleHints.colorScheme = Qt.ColorScheme.Light
        // 存字符串而不是 color：var 里放 QML 值类型是活引用，会跟着主题一起变，
        // 那样"切换前后不同"这条断言永远为假。
        var lightCanvas = String(Theme.canvasDefault)
        var lightAccent = String(Theme.accentEmphasis)

        Qt.styleHints.colorScheme = Qt.ColorScheme.Dark
        verify(lightCanvas !== String(Theme.canvasDefault), "切到深色后 canvas.default 必须当场变")
        verify(Qt.colorEqual(Theme.canvasDefault, "#0d1117"))
        verify(lightAccent !== String(Theme.accentEmphasis), "切到深色后 accent.emphasis 必须当场变")
        verify(Qt.colorEqual(buttonPrimary.fillRest, Theme.accentEmphasis), "控件上的派生色也要跟着换")

        Qt.styleHints.colorScheme = Qt.ColorScheme.Unknown
    }

    // 主按钮由 accent.emphasis 派生，不取 Primer 的绿色 button-primary。
    function test_primary_button_derives_from_accent() {
        Qt.styleHints.colorScheme = Qt.ColorScheme.Light
        verify(Qt.colorEqual(Theme.buttonPrimaryBg, Theme.accentEmphasis))
        verify(Qt.colorEqual(Theme.buttonPrimaryFg, Theme.fgOnEmphasis))
        verify(Qt.colorEqual(Theme.buttonBgDisabled, Theme.fgDisabled))
        // Primer 的 button-primary-bgColor-rest 是绿的 #1f883d，一律不许出现。
        verify(!Qt.colorEqual(Theme.buttonPrimaryBg, "#1f883d"))
        verify(luminance(Theme.buttonPrimaryBgHover) < luminance(Theme.buttonPrimaryBg), "浅色 hover 该比 rest 暗")
        verify(luminance(Theme.buttonPrimaryBgActive) < luminance(Theme.buttonPrimaryBgHover), "浅色 active 该比 hover 暗")

        Qt.styleHints.colorScheme = Qt.ColorScheme.Dark
        verify(Qt.colorEqual(Theme.buttonPrimaryBg, Theme.accentEmphasis))
        // Primer 深色那一档是 #238636，同样不许出现。
        verify(!Qt.colorEqual(Theme.buttonPrimaryBg, "#238636"))
        verify(luminance(Theme.buttonPrimaryBgHover) > luminance(Theme.buttonPrimaryBg),
               "深色 accent 已接近底色，hover 只能提亮")
        verify(luminance(Theme.buttonPrimaryBgActive) > luminance(Theme.buttonPrimaryBgHover), "深色 active 该比 hover 更亮")

        Qt.styleHints.colorScheme = Qt.ColorScheme.Unknown
    }

    // 填充按钮的白字对比度下限（ui.md「偏离与新增」记的档：静置/悬停/按压都不低于 3:1）。
    // 票 10 首版的深色按压底是 Qt.lighter 的产物，白字只剩 2.48/1.97:1，这条断言盯着它不许回来。
    function test_filled_button_contrast_floor() {
        var schemes = [Qt.ColorScheme.Light, Qt.ColorScheme.Dark]
        for (var s = 0; s < schemes.length; ++s) {
            Qt.styleHints.colorScheme = schemes[s]
            var fills = [[Theme.buttonPrimaryBg, "primary rest"], [Theme.buttonPrimaryBgHover, "primary hover"],
                [Theme.buttonPrimaryBgActive, "primary active"], [Theme.buttonDangerBg, "danger rest"],
                [Theme.buttonDangerBgHover, "danger hover"], [Theme.buttonDangerBgActive, "danger active"]]
            for (var i = 0; i < fills.length; ++i) {
                verify(contrastWithWhite(fills[i][0]) >= 3.0,
                       fills[i][0] + " 上的白字对比度 " + contrastWithWhite(fills[i][0]).toFixed(2) + " 低于 3:1")
            }
        }

        Qt.styleHints.colorScheme = Qt.ColorScheme.Dark
        verify(!Qt.colorEqual(Theme.buttonPrimaryBgActive, "#6ca5ff"), "深色按压底回到过浅的 #6ca5ff")
        verify(!Qt.colorEqual(Theme.buttonPrimaryBgHover, "#4890ff"), "深色悬停底回到过浅的 #4890ff")
        verify(!Qt.colorEqual(Theme.buttonDangerBgActive, "#ff9f9b"), "深色危险按压底回到过浅的 #ff9f9b")
        verify(luminance(Theme.buttonDangerBgHover) < luminance(Theme.buttonDangerBg),
               "深色危险按钮该越按越深：红在深底上本就亮，提亮只会掉对比度")

        Qt.styleHints.colorScheme = Qt.ColorScheme.Unknown
    }

    // rest / hover / active / focus / disabled 五态：底色、叠加层、焦点环各归各位。
    function test_five_states() {
        // rest：叠加层与焦点环都不出现，底就是 rest 色
        surface.hovered = false
        surface.pressed = false
        surface.focused = false
        surface.interactive = true
        compare(surface.overlay.opacity, 0)
        compare(surface.ring.opacity, 0)
        verify(Qt.colorEqual(surface.color, Theme.canvasDefault))
        compare(surface.border.width, Theme.borderWidth)

        // hover：叠加层淡入到 hover 色（动的是 opacity，不是 color）
        surface.hovered = true
        tryVerify(function () { return surface.overlay.opacity === 1 })
        verify(Qt.colorEqual(surface.overlay.color, Theme.canvasSubtle))
        compare(surface.ring.opacity, 0)

        // active：同一层叠加换成 active 色
        surface.pressed = true
        verify(Qt.colorEqual(surface.overlay.color, Theme.canvasInset))

        // focus：环显形，宿主边框仍是 1px（不许靠加粗表达焦点）
        surface.focused = true
        // 环走补间：同一轮事件循环里 opacity 还该停在 0，硬切会当场变 1。
        compare(surface.ring.opacity, 0, "焦点环必须淡入，不许硬切")
        tryVerify(function () { return surface.ring.opacity === 1 })
        compare(surface.ring.border.width, Theme.focusRingWidth)
        compare(surface.border.width, Theme.borderWidth)

        // disabled：悬停按压一律不出叠加层
        surface.interactive = false
        tryVerify(function () { return surface.overlay.opacity === 0 })
        compare(surface.ring.opacity, 1, "禁用与聚焦是两件事，环不该跟着消失")

        surface.interactive = true
        surface.hovered = false
        surface.pressed = false
        surface.focused = false
    }

    // 真控件上的接线：down / enabled / 键盘焦点都可写，hovered 只读（只能真鼠标，那一格交给样张页）。
    function test_control_states_are_wired() {
        var primary = buttonPrimary.background

        // rest
        compare(primary.overlay.opacity, 0)
        verify(Qt.colorEqual(primary.color, Theme.buttonPrimaryBg))
        verify(Qt.colorEqual(buttonPrimary.labelColor, Theme.fgOnEmphasis))

        // hover 的配色由标准底保证，这里只验透传
        compare(primary.hovered, buttonPrimary.hovered)

        // active
        buttonPrimary.down = true
        compare(primary.pressed, true)
        verify(Qt.colorEqual(primary.overlay.color, Theme.buttonPrimaryBgActive))
        buttonPrimary.down = false

        // focus
        buttonPrimary.forceActiveFocus(Qt.TabFocusReason)
        tryVerify(function () { return buttonPrimary.visualFocus })
        tryVerify(function () { return primary.ring.opacity === 1 })
        compare(primary.ring.border.width, Theme.borderWidth * 2, "环是 2px 描边")
        compare(primary.ring.width, primary.width + (Theme.focusRingOffset + Theme.focusRingWidth) * 2,
                "环要比宿主外扩 offset+width 一圈")
        compare(primary.ring.height, primary.height + (Theme.focusRingOffset + Theme.focusRingWidth) * 2)
        compare(primary.border.width, Theme.borderWidth, "焦点不许靠加粗边框表达")
        buttonPrimary.focus = false
        tryVerify(function () { return !buttonPrimary.visualFocus })
        tryVerify(function () { return primary.ring.opacity === 0 })

        // disabled
        buttonPrimary.enabled = false
        compare(primary.interactive, false)
        verify(Qt.colorEqual(buttonPrimary.fill, Theme.buttonBgDisabled))
        // 算出来的降级色必须真接在背景上：只验控件属性会放过「背景接了 fillRest」这种错。
        verify(Qt.colorEqual(primary.color, Theme.buttonBgDisabled))
        verify(Qt.colorEqual(primary.border.color, Theme.buttonBgDisabled))
        buttonPrimary.enabled = true

        // 文本框走 activeFocus：点一下就该显环，不必等键盘聚焦
        var field = textField.background
        compare(field.ring.opacity, 0)
        textField.forceActiveFocus()
        tryVerify(function () { return textField.activeFocus })
        tryVerify(function () { return field.ring.opacity === 1 })
        textField.focus = false
    }

    // 间距六档、圆角四档、边框 1px、动效三档：魔法数字的唯一出处。
    function test_scale_tokens() {
        compare([Theme.space1, Theme.space2, Theme.space3, Theme.space4, Theme.space5, Theme.space6],
                [4, 8, 12, 16, 24, 32])
        compare([Theme.radiusSm, Theme.radiusMd, Theme.radiusLg], [4, 6, 8])
        compare(Theme.borderWidth, 1)
        compare([Theme.focusRingWidth, Theme.focusRingOffset], [2, 2])
        compare([Theme.durationFast, Theme.durationBase, Theme.durationSlow], [120, 180, 240])
        compare(Theme.easingBezier, [0.2, 0, 0, 1])
        compare([Theme.pressScale, Theme.dialogEnterScale], [0.96, 0.98])
        compare([Theme.fontSizeMeta, Theme.fontSizeBody, Theme.fontSizeSection,
            Theme.fontSizePageTitle, Theme.fontSizeDisplay], [12, 14, 16, 20, 24])
        compare([Theme.fontWeightRegular, Theme.fontWeightSemibold], [400, 600])
    }

    // 字号一律 pixelSize（pointSize 会随 logicalDPI 漂），中英混排靠 contextFontMerging，
    // 数字列用 tnum 才不会行间左右晃。
    function test_typography_rules() {
        var controls = [buttonPrimary, buttonGhost, buttonDanger, textField, comboBox, checkBox,
            menuItemRest]
        for (var i = 0; i < controls.length; ++i) {
            var c = controls[i]
            compare(c.font.pixelSize, Theme.fontSizeBody, "字号必须走 pixelSize 且取 body 档")
            compare(c.font.contextFontMerging, true, "中英混排要开 contextFontMerging")
            compare(c.font.family, Theme.fontFamilyUi)
            compare(c.font.weight, Theme.fontWeightRegular)
        }

        // 继承应用默认字体的文本，主族必须是 UI 族：多族列表在 C++ 侧给（src/app/fontsetup.cpp），
        // 没设上时中文系统上这里会是 Microsoft YaHei UI，界面上的中文于是掉 SimSun。
        compare(labelBody.fontInfo.family, Theme.fontFamilyUi, "应用默认字体没带上多族列表")

        // 两个字体族都必须真在这台机器上：Theme 启动时会报错退出，这里再给一条清楚的断言。
        compare(uiFontProbe.fontInfo.family, Theme.fontFamilyUi, "系统里没有 UI 字体族")
        compare(iconFontProbe.fontInfo.family, Theme.fontFamilyIcon, "系统里没有图标字体族")

        verify(onesProportionalMetrics.advanceWidth < zerosProportionalMetrics.advanceWidth,
               "前提：比例字形下 1 比 0 窄，否则这条 tnum 断言没有意义")
        compare(onesTabularMetrics.advanceWidth, zerosTabularMetrics.advanceWidth)
    }

    // 行高走 FixedHeight：比例行高在 YaHei 上会白吞行高（win metrics 偏大）。
    function test_fixed_line_height() {
        compare(labelBody.lineHeightMode, Text.FixedHeight)
        compare(labelBody.lineHeight, Theme.lineHeightBody)
        compare([Theme.lineHeightMeta, Theme.lineHeightBody, Theme.lineHeightSection,
            Theme.lineHeightPageTitle, Theme.lineHeightDisplay], [16, 20, 24, 28, 32])
    }

    // 命中区下限：图标按钮 24×24，工具条按钮 32 高。视觉尺寸可以更小，命中区不许缩。
    function test_hit_areas() {
        compare(buttonPrimary.implicitHeight, Theme.controlHeight)
        compare(textField.implicitHeight, Theme.controlHeight)
        compare(comboBox.implicitHeight, Theme.controlHeight)
        verify(Theme.controlHeight >= Theme.hitAreaToolbar)

        // 空文字的按钮就是图标按钮：只靠 padding 也必须撑到 24×24。
        verify(buttonIconOnly.implicitWidth >= Theme.hitAreaIcon,
               "图标按钮命中区宽 " + buttonIconOnly.implicitWidth + " < " + Theme.hitAreaIcon)
        verify(buttonIconOnly.implicitHeight >= Theme.hitAreaIcon,
               "图标按钮命中区高 " + buttonIconOnly.implicitHeight + " < " + Theme.hitAreaIcon)
        verify(checkBox.implicitHeight >= Theme.hitAreaIcon)
        compare(checkBox.indicator.implicitWidth, Theme.indicatorSize)
        compare(progressBar.implicitHeight, Theme.trackHeight)
        compare(scrollBar.implicitWidth, Theme.scrollBarThickness)
    }

    // 焦点环 = 2px 描边 + 2px 外偏移，环内透明。
    function test_focus_ring_geometry() {
        var outset = Theme.focusRingOffset + Theme.focusRingWidth
        compare(ring.width, ringTarget.width + outset * 2)
        compare(ring.height, ringTarget.height + outset * 2)
        compare(ring.border.width, Theme.focusRingWidth)
        compare(ring.radius, Theme.radiusMd + outset)
        verify(Qt.colorEqual(ring.border.color, Theme.accentFg))
        compare(ring.color.a, 0, "环内部必须透明，只留描边")
    }

    // 四变体的角色分工：ghost 静置透明（占位边框防跳版），danger 是填充型，primary 由 accent 派生。
    function test_button_roles() {
        compare(buttonGhost.fillRest.a, 0, "ghost 静置必须透明")
        verify(Qt.colorEqual(buttonGhost.edgeColor, Theme.borderTransparent))
        verify(Qt.colorEqual(buttonGhost.fillHover, Theme.buttonInvisibleBgHover))
        verify(Qt.colorEqual(buttonGhost.fillActive, Theme.buttonInvisibleBgActive))
        verify(Qt.colorEqual(buttonDanger.fillRest, Theme.buttonDangerBg))
        verify(Qt.colorEqual(buttonDanger.fillRest, Theme.dangerFg))
        verify(Qt.colorEqual(buttonPrimary.fillRest, Theme.accentEmphasis))
        verify(Qt.colorEqual(buttonPrimary.edgeColor, Theme.accentEmphasis))

        // 禁用态：填充型换底到 fg.disabled，ghost 保持透明只降字色。
        buttonDanger.enabled = false
        verify(Qt.colorEqual(buttonDanger.fill, Theme.buttonBgDisabled))
        verify(Qt.colorEqual(buttonDanger.labelColor, Theme.fgOnEmphasis))
        buttonDanger.enabled = true

        buttonGhost.enabled = false
        compare(buttonGhost.fill.a, 0)
        verify(Qt.colorEqual(buttonGhost.labelColor, Theme.fgDisabled))
        buttonGhost.enabled = true
    }

    // 菜单是就地展开的弹出层，同样不出阴影：分层只靠 1px border.default 与 canvas 亮度差
    // （ui.md「阴影」一节记了 MultiEffect 在本机画不出来的实测，两个主题都是）。
    function test_menu_surface_follows_the_no_shadow_rule() {
        var surface = menu.background
        compare(surface.border.width, Theme.borderWidth)
        verify(Qt.colorEqual(surface.border.color, Theme.borderDefault))
        verify(Qt.colorEqual(surface.color, Theme.canvasDefault))
        compare(surface.radius, Theme.radiusLg)
    }

    function test_menu_item_states() {
        // 勾走图标字体而不是 Basic 的 check.png：那张图跟 palette 配色，
        // 深色主题下会是深色勾压在深色底上。
        compare(menuItemChecked.indicator.font.family, Theme.fontFamilyIcon)
        verify(Qt.colorEqual(menuItemChecked.indicator.color, Theme.fgDefault))
        verify(menuItemChecked.indicator.text.length > 0, "勾选的项必须有勾")
        // 没勾的项字形必须留空：勾那个 Text 是有宽度的，留着会把不可勾选的项也顶出一格左边距。
        compare(menuItemRest.indicator.text, "")

        // 选中项的底是 accent.muted，静置项透明：菜单里当前选的是哪一个要一眼看得出。
        // 选中是持久底色，留在底上；瞬时的按下/高亮走叠加层淡入，不直接换 color。
        verify(Qt.colorEqual(menuItemChecked.background.color, Theme.accentMuted))
        compare(menuItemRest.background.color.a, 0, "静置的菜单项不许有底")
        compare(menuItemRest.background.radius, Theme.radiusSm)
        compare(menuItemRest.background.overlay.opacity, 0)

        // 按下与高亮用按钮那套 invisible 叠加色，与 ComboBox 的下拉项同源。
        menuItemRest.down = true
        compare(menuItemRest.background.overlay.opacity, 0, "高亮必须淡入，不许硬切")
        tryVerify(function () { return menuItemRest.background.overlay.opacity === 1 })
        verify(Qt.colorEqual(menuItemRest.background.overlay.color, Theme.buttonInvisibleBgActive))
        menuItemRest.down = false
        tryVerify(function () { return menuItemRest.background.overlay.opacity === 0 })

        verify(Qt.colorEqual(menuItemDisabled.contentItem.color, Theme.fgDisabled))

        // 命中区下限 24：菜单项比它矮就点不准。
        verify(menuItemRest.implicitHeight >= Theme.hitAreaIcon,
               "菜单项高 " + menuItemRest.implicitHeight + " < " + Theme.hitAreaIcon)
    }

    // 设置窗左栏导航行（v0.2 票 02）：选中照 MenuItem checked 的 treatment，
    // 悬停/按下走既有叠加层淡入，行高 32、文字左对齐。
    function test_nav_item_states() {
        // 选中项的底是 accent.muted，静置项透明：左栏当前选的是哪一类要一眼看得出。
        verify(Qt.colorEqual(navItemChecked.background.color, Theme.accentMuted))
        compare(navItemRest.background.color.a, 0, "静置的导航行不许有底")
        compare(navItemRest.background.radius, Theme.radiusSm)
        compare(navItemRest.background.overlay.opacity, 0)

        // 选中文字 accent.fg + 半粗（中文不用 700），静置 fg.default。
        verify(Qt.colorEqual(navItemChecked.contentItem.color, Theme.accentFg))
        compare(navItemChecked.font.weight, Theme.fontWeightSemibold)
        verify(Qt.colorEqual(navItemRest.contentItem.color, Theme.fgDefault))
        compare(navItemRest.font.weight, Theme.fontWeightRegular)
        compare(navItemRest.contentItem.horizontalAlignment, Text.AlignLeft)

        // 按下用按钮那套 invisible 叠加色，淡入不许硬切（与 MenuItem 同源）。
        navItemRest.down = true
        compare(navItemRest.background.overlay.opacity, 0, "按下必须淡入，不许硬切")
        tryVerify(function () { return navItemRest.background.overlay.opacity === 1 })
        verify(Qt.colorEqual(navItemRest.background.overlay.color, Theme.buttonInvisibleBgActive))
        navItemRest.down = false
        tryVerify(function () { return navItemRest.background.overlay.opacity === 0 })

        // 选中项不叠悬停底（同 TabButton 的理由）：它已经有持久底与 accent 字色。
        compare(navItemChecked.background.overlay.opacity, 0)

        verify(Qt.colorEqual(navItemDisabled.contentItem.color, Theme.fgDisabled))

        // 行高是控件高度档 32；焦点环跟底走，静置不显。
        compare(navItemRest.implicitHeight, Theme.controlHeight)
        compare(navItemRest.background.ring.opacity, 0)

        // 焦点环跟底走：Tab 聚焦亮环（NavItem 把 visualFocus 绑给 ControlSurface.focused）。
        navItemRest.forceActiveFocus(Qt.TabFocusReason)
        tryVerify(function () { return navItemRest.background.ring.opacity === 1 })
        navItemRest.focus = false
        tryVerify(function () { return navItemRest.background.ring.opacity === 0 })

        // 选中以 clicked 递出：鼠标点一下计数（键盘那路见下注）。
        mouseClick(navItemRest, 80, 16)
        compare(navItemRest.clicks, 1)
        // 键盘路（Tab 聚焦 + Space/Enter 选中）在本机 QTest 里验不了：keyClick 对
        // QQuickItem 递任何键都 qasciikey ASSERT（Qt 6.8 Windows 平台限制，票 18 Ctrl+F
        // 同款代价）。焦点环那半上面已钉；Space/Enter 选中由真窗口 SendInput 验收兜。
        navItemRest.focus = false

        // 悬停门真鼠标验：静置行悬停淡入 invisible 悬停色；选中行不叠悬停底。
        mouseMove(navItemRest, 80, 16)
        tryVerify(function () { return navItemRest.background.overlay.opacity === 1 })
        verify(Qt.colorEqual(navItemRest.background.overlay.color, Theme.buttonInvisibleBgHover))
        mouseMove(navItemChecked, 80, 16)
        wait(250)
        compare(navItemChecked.background.overlay.opacity, 0, "选中项不许再叠悬停底")
        tryVerify(function () { return navItemRest.background.overlay.opacity === 0 })
        mouseMove(testCase, 700, 900)
    }

    // 按压只缩 contentItem 与 background 两个子项：Control 自身 scale 必须恒为 1。
    // 探针实测整控件 scale 会让命中区跟着变换收缩（0.98 档左右各让 0.52px、上下各 0.32px，
    // 0.97 档 0.78 / 0.48px），最外圈那不到半像素的点击会被吞；只缩子项则命中区零变化。
    function test_press_scale_is_children_only() {
        compare(buttonPrimary.scale, 1)
        compare(iconButtonDemo.scale, 1)

        buttonPrimary.down = true
        compare(buttonPrimary.contentItem.scale, 1, "补间没起步时子项还该是 1，硬缩会跳过回弹")
        tryVerify(function () { return buttonPrimary.contentItem.scale === Theme.pressScale })
        tryVerify(function () { return buttonPrimary.background.scale === Theme.pressScale })
        compare(buttonPrimary.scale, 1, "Control 自身几何不许动：命中区会跟着缩")
        buttonPrimary.down = false
        tryVerify(function () { return buttonPrimary.contentItem.scale === 1 })
        tryVerify(function () { return buttonPrimary.background.scale === 1 })

        iconButtonDemo.down = true
        tryVerify(function () { return iconButtonDemo.contentItem.scale === Theme.pressScale })
        tryVerify(function () { return iconButtonDemo.background.scale === Theme.pressScale })
        compare(iconButtonDemo.scale, 1, "图标按钮 24×24 的命中区更经不起缩")
        iconButtonDemo.down = false
        tryVerify(function () { return iconButtonDemo.contentItem.scale === 1 })
    }

    // 勾选形淡入 fast：方块本来就在淡，勾不能再走 visible 硬切（同一个组件两条时间轴）。
    function test_check_glyph_fades() {
        compare(checkBox.checkState, Qt.Checked)
        compare(checkBox.checkGlyph.opacity, 1)

        checkBox.checked = false
        compare(checkBox.checkGlyph.opacity, 1, "勾必须淡出，不许硬切")
        tryVerify(function () { return checkBox.checkGlyph.opacity === 0 })

        checkBox.checked = true
        tryVerify(function () { return checkBox.checkGlyph.opacity === 1 })
    }

    // 弹出层进出都要有 Transition：对话框走 slow 加 scale，菜单与下拉走 base 只做 opacity。
    // slow / base 两档不许再当死 token（只有定义与断言、零控件用）。
    function test_popup_enter_exit_are_wired() {
        verify(dialogDemo.enter !== null, "对话框必须有进场 Transition")
        verify(dialogDemo.exit !== null, "退场也要有：只进不出的对话框关起来是硬切")

        verify(menu.enter !== null, "菜单必须有进场 Transition：就地展开不许硬切")
        verify(menu.exit !== null, "菜单退场也要有")
        verify(comboBox.popup.enter !== null, "下拉必须有进场 Transition")
        verify(comboBox.popup.exit !== null, "下拉退场也要有")
    }

    // 图标码点钉死在 ui.md 的图标表上。机器查不了字形对错——E777 在两个图标字体里都是个
    // 逆时针环形箭头，设置入口顶着它活到 2026-11 才被人眼抓到——所以这里只钉「验过的码点」，
    // 谁改码点谁先改 ui.md 的表；字形对不对仍归样张人审（gallery/preview.qml）。
    function test_icon_codepoints_match_contract() {
        compare(Theme.iconChevronDown, "\ue70d")
        compare(Theme.iconChevronRight, "\ue76c", "子菜单右箭头 E76C（票 22），字形经样张人审")
        compare(Theme.iconCheck, "\ue73e")
        compare(Theme.iconPlay, "\ue768")
        compare(Theme.iconDelete, "\ue74d")
        compare(Theme.iconFolder, "\ue838")
        compare(Theme.iconSettings, "\ue713", "设置是齿轮 E713；E777 是逆时针环形箭头")
        compare(Theme.iconWarning, "\ue7ba", "警告是三角 E7BA；E9CE 是圆圈问号")
        compare(Theme.iconSort, "\ue8cb", "排序是上下箭头 E8CB（v0.3 票 01），字形经栅格化比对")
        compare(Theme.iconLightbulb, "\ue82f", "Smart Mode 灯泡 E82F（v0.3 票 03），字形经两族栅格化比对")
        compare(Theme.iconPause, "\ue769", "暂停 E769（v0.3 票 09），与 E768 播放同族，字形经两族栅格化比对")
        compare(Theme.iconCancel, "\ue711", "取消 E711（v0.3 票 09），字形经两族栅格化比对")
        compare(Theme.iconMore, "\ue712", "任务菜单 E712，两族均为水平三点")
        compare(Theme.iconGrid, "\ue80a", "封面网格 E80A（v0.6 票 07），两族栅格化比对为九宫格")
        compare(Theme.iconList, "\ue8fd", "列表 E8FD（v0.6 票 07），两族栅格化比对为带点列表")
    }

    // Smart Mode 开关（v0.3 票 03）：轨道 40×20 全圆、拇指 16；开态绿轨道白拇指、
    // 关态白底灰边灰拇指；拇指位移走 transform 补间不许硬切；焦点环跟着底走；
    // 白拇指对绿轨道三态都不低于 3:1（与填充按钮同一档）。Switch 与 CheckBox 一样不缩。
    function test_switch_states() {
        var schemes = [Qt.ColorScheme.Light, Qt.ColorScheme.Dark]
        for (var s = 0; s < schemes.length; ++s) {
            Qt.styleHints.colorScheme = schemes[s]
            var fills = [[Theme.switchOnBg, "switch rest"], [Theme.switchOnBgHover, "switch hover"],
                [Theme.switchOnBgActive, "switch active"]]
            for (var i = 0; i < fills.length; ++i) {
                verify(contrastWithWhite(fills[i][0]) >= 3.0,
                       fills[i][0] + " 上的白拇指对比度 " + contrastWithWhite(fills[i][0]).toFixed(2) + " 低于 3:1")
            }
        }
        Qt.styleHints.colorScheme = Qt.ColorScheme.Light

        compare(smartSwitch.track.implicitWidth, Theme.switchTrackWidth)
        compare(smartSwitch.track.implicitHeight, Theme.switchTrackHeight)
        compare(smartSwitch.track.radius, Theme.radiusFull)
        compare(smartSwitch.thumb.width, Theme.switchThumbSize)
        compare(smartSwitch.thumb.height, Theme.switchThumbSize)

        // 开：绿轨道白拇指，拇指钉在轨道右端（内缩由差值算出）。
        smartSwitch.checked = true
        verify(Qt.colorEqual(smartSwitch.track.fill, Theme.switchOnBg))
        verify(Qt.colorEqual(smartSwitch.thumb.color, Theme.fgOnEmphasis))
        var inset = (Theme.switchTrackHeight - Theme.switchThumbSize) / 2
        tryVerify(function () { return smartSwitch.thumbShift.x === Theme.switchTrackWidth - Theme.switchThumbSize - inset })

        // 关：拇指滑回左端——补间没起步时还该停在右端，硬切会当场到左端。
        smartSwitch.checked = false
        compare(smartSwitch.thumbShift.x, Theme.switchTrackWidth - Theme.switchThumbSize - inset,
                "拇指必须滑动，不许硬切")
        tryVerify(function () { return smartSwitch.thumbShift.x === inset })
        verify(Qt.colorEqual(smartSwitch.track.fill, Theme.canvasDefault))
        verify(Qt.colorEqual(smartSwitch.track.edge, Theme.borderDefault))
        verify(Qt.colorEqual(smartSwitch.thumb.color, Theme.fgMuted))
        verify(Qt.colorEqual(smartSwitch.contentItem.color, Theme.fgDefault))

        // 焦点环跟着底走（ControlSurface 同款）；宿主边框仍是 1px。
        smartSwitch.forceActiveFocus(Qt.TabFocusReason)
        tryVerify(function () { return smartSwitch.track.ring.opacity === 1 })
        compare(smartSwitch.track.border.width, Theme.borderWidth)
        smartSwitch.focus = false

        // 禁用：底降 canvasSubtle、拇指与字降 fg.disabled。
        smartSwitch.enabled = false
        verify(Qt.colorEqual(smartSwitch.track.fill, Theme.canvasSubtle))
        verify(Qt.colorEqual(smartSwitch.thumb.color, Theme.fgDisabled))
        verify(Qt.colorEqual(smartSwitch.contentItem.color, Theme.fgDisabled))
        smartSwitch.enabled = true

        // 按压不缩（与 CheckBox 同一档：小控件叠缩放就打架）。
        smartSwitch.down = true
        compare(smartSwitch.scale, 1)
        compare(smartSwitch.contentItem.scale, 1)
        smartSwitch.down = false
        smartSwitch.checked = true

        Qt.styleHints.colorScheme = Qt.ColorScheme.Unknown
    }

    // ToolTip 是弹出层：1px border.default + canvas.default，不套 ControlSurface
    // （与 Menu 同一条理由：弹出层没有悬停/按压/焦点语义）。票 19 首建。
    function test_tooltip_surface_follows_the_no_shadow_rule() {
        var surface = toolTipDemo.background
        compare(surface.border.width, Theme.borderWidth)
        verify(Qt.colorEqual(surface.border.color, Theme.borderDefault))
        verify(Qt.colorEqual(surface.color, Theme.canvasDefault))
        compare(surface.radius, Theme.radiusLg)
        verify(Qt.colorEqual(toolTipDemo.contentItem.color, Theme.fgDefault))
        compare(toolTipDemo.contentItem.font.pixelSize, Theme.fontSizeMeta)
        compare(toolTipDemo.contentItem.lineHeightMode, Text.FixedHeight)
        compare(toolTipDemo.contentItem.lineHeight, Theme.lineHeightMeta)
        verify(toolTipDemo.enter !== null, "提示进出也要有 Transition，不许硬切")
        verify(toolTipDemo.exit !== null)
    }

    // 保存位置下拉（票 19 定型、v0.3 票 02 改内联文字式）：无盒底无边框、
    // 路径等宽中间省略 + 常驻箭头；聚焦走焦点环不改字色（与 ComboBox 同款状态语言）。
    // hover 底纹只读、归样张与真窗口。
    function test_save_location_path_states() {
        compare(savePath.text, fakeSession.libraryDirectory)
        compare(savePath.implicitHeight, Theme.hitAreaToolbar)
        // forceActiveFocus 绕过 focusPolicy，验不了 Tab 可达性；这条直接钉住它。
        verify(savePath.activeFocusOnTab, "路径必须能 Tab 聚焦")

        var surface = savePath.background
        verify(Qt.colorEqual(surface.color, Theme.transparent), "内联式无盒底")
        verify(Qt.colorEqual(surface.border.color, Theme.borderTransparent), "内联式无边框")
        compare(surface.radius, Theme.radiusMd)

        var label = savePath.pathLabel
        verify(Qt.colorEqual(label.color, Theme.fgDefault))
        compare(label.font.family, Theme.fontFamilyMono)
        compare(label.elide, Text.ElideMiddle)
        // 动态宽（2026-12-13 二轮）：隐式宽 = 路径自然宽 + 内衬。Control 默认隐式宽
        // 不吃自定义 contentItem（实测 0），显式公式是契约，preferred 靠它等于内容宽。
        compare(savePath.implicitWidth,
                label.implicitWidth + Theme.space1 + savePath.chevron.implicitWidth
                + savePath.leftPadding + savePath.rightPadding)

        compare(savePath.chevron.text, Theme.iconChevronDown)
        verify(savePath.chevron.visible, "下拉箭头必须常驻：纯路径静置时与只读文本无异")
        verify(Qt.colorEqual(savePath.chevron.color, Theme.fgMuted))

        savePath.forceActiveFocus(Qt.TabFocusReason)
        tryVerify(function () { return savePath.visualFocus })
        tryVerify(function () { return surface.ring.opacity === 1 })
        compare(surface.ring.border.width, Theme.focusRingWidth)
        verify(Qt.colorEqual(label.color, Theme.fgDefault), "聚焦走焦点环，不改字色")

        savePath.focus = false
        tryVerify(function () { return !savePath.visualFocus })
        tryVerify(function () { return surface.ring.opacity === 0 })
    }

    // 点击开的是就地菜单（换目录… / 打开库目录），不是直接弹原生目录对话框。
    // 弹层与旁边 ComboBox 的弹层同一份契约（票 19 四编，用户第四次验收反馈）：
    // 宽度铺满盒子、左对齐、贴不下翻到上方、上下边距 space2、打开时第一项带默认高亮。
    function test_save_location_path_opens_menu() {
        var menu = savePath.menu
        compare(menu.width, savePath.width, "弹层宽度铺满盒子，与 ComboBox 弹层同款")
        compare(menu.x, 0)
        compare(menu.overlap, 0)
        compare(menu.topMargin, Theme.space2)
        compare(menu.bottomMargin, Theme.space2)
        // ComboBox 的下拉项是 Basic.ItemDelegate（默认 padding 12），文字左边界要对齐。
        compare(menu.itemAt(0).leftPadding, Theme.space3)

        savePath.clicked()
        tryVerify(function () { return menu.visible })
        // Popup 的 x/y 打开后才生效，贴边翻转的断言放在可见之后。
        compare(menu.y, menu.fitsBelow ? savePath.height + Theme.space1
                                       : -menu.height - Theme.space1)
        compare(menu.count, 2)
        compare(menu.currentIndex, 0, "打开时第一项默认高亮，与 ComboBox 打开带当前项高亮同款")
        verify(menu.itemAt(0).highlighted)
        menu.close()
        tryVerify(function () { return !menu.visible })
    }

    // 按底色找矩形：已处理徽章是 neutralEmphasis、水印徽章是 doneMuted，行内各只有一处
    // （徽章上的字分别是 fgOnEmphasis / doneFg，不会误命中）。不靠子项下标——
    // 布局顺序改了断言不该跟着碎。
    function findColoredRect(item, color) {
        for (var i = 0; i < item.children.length; ++i) {
            var c = item.children[i]
            if (c.color !== undefined && Qt.colorEqual(c.color, color))
                return c
            var deep = findColoredRect(c, color)
            if (deep)
                return deep
        }
        return null
    }

    function metricColumns(item, out) {
        for (var i = 0; i < item.children.length; ++i) {
            var c = item.children[i]
            if (c.text !== undefined
                    && (c.width === Theme.metadataColumnWidth || c.width === Theme.fpsColumnWidth))
                out.push(c)
            metricColumns(c, out)
        }
        return out
    }

    // 出处列固定列宽（ui.md 条目行的密度）：后端名长短只改列内留白，
    // 已处理徽章、两列数值、水印徽章右缘的列位都不许逐行漂。
    function test_entry_row_columns_align_across_backends() {
        var rows = [alignRowYt, alignRowDy, alignRowWx, alignRowDtk]
        var chipX = 0
        var watermarkRight = 0
        var columnX = []
        for (var i = 0; i < rows.length; ++i) {
            var chip = findColoredRect(rows[i], Theme.neutralEmphasis)
            verify(chip !== null, "第 " + i + " 行没找到已处理徽章")
            var watermark = findColoredRect(rows[i], Theme.doneMuted)
            verify(watermark !== null, "第 " + i + " 行没找到水印徽章")
            var cols = metricColumns(rows[i], [])
            compare(cols.length, 3, "数值列（大小/分辨率/帧率）空文本也留固定占位")

            var chipPos = chip.mapToItem(testCase, 0, 0)
            var watermarkPos = watermark.mapToItem(testCase, watermark.width, 0)
            var xs = []
            for (var j = 0; j < cols.length; ++j)
                xs.push(cols[j].mapToItem(testCase, 0, 0).x)

            if (i === 0) {
                chipX = chipPos.x
                watermarkRight = watermarkPos.x
                columnX = xs
            } else {
                compare(chipPos.x, chipX, "已处理徽章列位被后端名长短推着走了")
                compare(watermarkPos.x, watermarkRight, "水印徽章不再钉行右端")
                for (var k = 0; k < xs.length; ++k)
                    compare(xs[k], columnX[k], "数值列 " + k + " 列位逐行不齐")
            }
        }
        verify(alignBadgeWorst.implicitWidth <= Theme.provenanceColumnWidth,
               "最长后端名 + 覆盖箭头 + 水印徽章装不进出处列宽")
    }

    // 播放叠层（v0.3 票 01）：scrim 圆底（radius = 宽的一半，与时长角标的 radiusSm 区分）、
    // 库行常驻显形、非库行不画；点击与行尾播放钮同一个信号。
    function findPlayOverlay(item) {
        for (var i = 0; i < item.children.length; ++i) {
            var c = item.children[i]
            // 按固定尺寸认：空时长角标宽 8 时 radius×2 也等于宽，光看圆形会认错。
            if (c.width === Theme.hitAreaIcon + Theme.space1
                    && c.height === Theme.hitAreaIcon + Theme.space1
                    && c.radius * 2 === c.width
                    && Qt.colorEqual(c.color, Theme.thumbnailScrim))
                return c
            var deep = findPlayOverlay(c)
            if (deep)
                return deep
        }
        return null
    }

    function test_entry_row_play_overlay_only_for_library() {
        var libraryOverlay = findPlayOverlay(overlayRowLibrary)
        verify(libraryOverlay !== null, "库行没找到播放叠层")
        verify(libraryOverlay.visible, "库行的播放叠层应常驻显形")
        verify(findPlayOverlay(overlayRowPending) === null
                   || !findPlayOverlay(overlayRowPending).visible,
               "非库行不该画播放叠层")

        mouseClick(libraryOverlay, libraryOverlay.width / 2, libraryOverlay.height / 2)
        compare(overlayPlaySpy.count, 1, "点叠层应递 playClicked")
    }

    // ---- v0.6 票 07：合集封面卡片契约 ----

    // 认 Thumbnail：progress / source / durationText 三件齐才是它（Image 只有 source）。
    function findThumbnail(item) {
        for (var i = 0; i < item.children.length; ++i) {
            var c = item.children[i]
            if (c.progress !== undefined && c.source !== undefined && c.durationText !== undefined)
                return c
            var deep = findThumbnail(c)
            if (deep)
                return deep
        }
        return null
    }

    function test_collection_card_shape_and_placeholder() {
        compare(coverCard.width, Theme.collectionCardWidth)
        compare(coverCard.height, Theme.collectionCardHeight)

        var cover = findThumbnail(coverCard)
        verify(cover !== null, "卡片封面应复用 Thumbnail（骨架占位政策与实体行一致）")
        compare(cover.width, Theme.collectionCardWidth, "封面铺满卡宽")
        compare(cover.height, Theme.collectionCardCoverHeight)
        compare(cover.width * 9, cover.height * 16, "封面 16:9")
        verify(findColoredRect(cover, Theme.neutralMuted) !== null,
               "无封面停骨架（neutralMuted 底），不闪白不留空洞")

        var title = findText(coverCard, "Never Gonna Give You Up")
        verify(title !== null, "卡片应显示合集标题")
        compare(title.elide, Text.ElideRight)
        compare(title.font.pixelSize, Theme.fontSizeBody)
        verify(Qt.colorEqual(title.color, Theme.fgDefault))
        compare(title.lineHeight, Theme.lineHeightBody)

        var longTitle = findText(longTitleCard, longTitleCard.title)
        verify(longTitle !== null)
        verify(longTitle.implicitWidth > longTitle.width, "长标题自然宽应超出卡宽（省略真在发生）")
        verify(longTitle.width <= longTitleCard.width, "长标题不许溢出卡片")

        var count = findText(coverCard, "3 条")
        verify(count !== null, "卡片应显示库条目计数")
        compare(count.font.pixelSize, Theme.fontSizeMeta)
        verify(Qt.colorEqual(count.color, Theme.fgMuted))
        compare(count.font.features.tnum, 1, "计数是数字列，取等宽字形")
    }

    function test_collection_card_opens_by_mouse_and_keyboard() {
        verify(coverCard.activeFocusOnTab, "卡片必须能 Tab 聚焦（键盘路径）")
        mouseClick(coverCard, coverCard.width / 2, coverCard.height / 2)
        compare(cardOpenSpy.count, 1, "点卡片应递 opened")
        coverCard.forceActiveFocus(Qt.TabFocusReason)
        verify(coverCard.activeFocus)
        keyClick(Qt.Key_Return)
        compare(cardOpenSpy.count, 2, "Enter 进详情")
        keyClick(Qt.Key_Space)
        compare(cardOpenSpy.count, 3, "空格进详情")
    }

    // ---- 票 22：格式下拉与子菜单箭头 ----

    // 按文字找可见的 Text（行内状态文案没有 alias，按内容认不靠子项下标）。
    function findText(item, str) {
        for (var i = 0; i < item.children.length; ++i) {
            var c = item.children[i]
            if (c.text !== undefined && c.text === str && c.visible)
                return c
            var deep = findText(c, str)
            if (deep)
                return deep
        }
        return null
    }

    // 按字形找 Text（子菜单箭头藏在 background 里，不靠子项下标）。
    function findGlyph(item, glyph) {
        for (var i = 0; i < item.children.length; ++i) {
            var c = item.children[i]
            if (c.text !== undefined && c.text === glyph)
                return c
            var deep = findGlyph(c, glyph)
            if (deep)
                return deep
        }
        return null
    }

    // v0.3 票 02：工具条下拉内联文字式（反转 88 盒政策）——无盒底无边框，
    // 悬停/按压走 invisible 底纹、焦点环契约不破（IconButton 同款透明 ControlSurface）。
    // 单条测试中途失败也不把灰掉态/开着的菜单留给下一条（连锁红）。
    function cleanup() {
        formatSelect.disabledReason = ""
        formatSelect.audioMode = false
        formatSelect.audioIndex = 0
        formatSelect.audioLabels = []
        formatSelect.containerIndex = 0
        formatSelect.codecIndex = 0
        formatSelect.summary = "保持原样"
        formatSelect.menu.close()
        submenuHost.close()
        comboBox.inline = false
    }

    function test_format_select_inline_shape() {
        compare(formatSelect.implicitHeight, Theme.controlHeight)
        verify(formatSelect.implicitWidth < Theme.controlImplicitWidth,
               "内联式按内容自然宽，不再背 200 隐式宽")
        verify(formatSelect.activeFocusOnTab, "格式下拉必须能 Tab 聚焦")

        var surface = formatSelect.background
        verify(Qt.colorEqual(surface.color, Theme.transparent), "内联式无盒底")
        verify(Qt.colorEqual(surface.border.color, Theme.borderTransparent), "内联式无边框")
        compare(surface.radius, Theme.radiusMd)

        compare(formatSelect.summaryLabel.text, "保持原样")
        verify(Qt.colorEqual(formatSelect.summaryLabel.color, Theme.fgDefault), "值是黑字")
        compare(formatSelect.chevron.text, Theme.iconChevronDown)
        verify(formatSelect.chevron.visible, "下拉箭头必须常驻")
        verify(Qt.colorEqual(formatSelect.chevron.color, Theme.fgMuted))

        formatSelect.forceActiveFocus(Qt.TabFocusReason)
        tryVerify(function () { return formatSelect.visualFocus })
        tryVerify(function () { return surface.ring.opacity === 1 })
        verify(Qt.colorEqual(formatSelect.summaryLabel.color, Theme.fgDefault),
               "聚焦走焦点环，不改字色")
        formatSelect.focus = false
        tryVerify(function () { return !formatSelect.visualFocus })
    }

    // ComboBox 的 inline 变体：设置窗保留盒子，工具条走内联（一份控件两种上下文）。
    function test_inline_combo_boxless_and_boxed_restores() {
        var surface = comboBox.background
        verify(Qt.colorEqual(surface.color, Theme.buttonDefaultBg), "默认仍是盒子")
        comboBox.inline = true
        verify(Qt.colorEqual(surface.color, Theme.transparent), "inline 无盒底")
        verify(Qt.colorEqual(surface.border.color, Theme.borderTransparent), "inline 无边框")
        verify(Qt.colorEqual(comboBox.contentItem.color, Theme.fgDefault), "inline 值是黑字")
        comboBox.inline = false
        verify(Qt.colorEqual(surface.color, Theme.buttonDefaultBg), "复原盒子")
    }

    // 工具条统一宽（2026-12-13 定案）：三颗下拉取最宽候选而不是当前值自然宽，
    // 宽度不随选择跳动；箭头钉盒内右缘（三轮定案），多出的宽是值与箭头之间的空档。
    function test_toolbar_select_uniform_width_and_inner_right_chevron() {
        const groups = [["视频", "音频"],
                        ["原始", "最高可用", "4K", "1080p", "720p"],
                        ["保持原样", "MP4", "MKV"]]
        const uniform = Theme.toolbarSelectWidth(groups)
        // 宽 = max(最宽候选 + 内联内衬, 弹层可读下限)：四字候选 84 < 100 取下限——
        // 盒与弹层同宽不割裂（2026-12-13 二轮反馈）。
        compare(uniform, Math.max(Math.ceil(Theme.toolbarSelectMetrics.advanceWidth("最高可用"))
                + Theme.space1 * 3 + Theme.indicatorSize, Theme.selectPopupMinWidth))
        compare(uniform, Theme.selectPopupMinWidth)
        verify(uniform < Theme.controlImplicitWidth, "统一宽仍是内联量级，不背盒子隐式宽")

        const savedModel = comboBox.model
        const savedWidth = comboBox.width
        comboBox.model = ["视频", "最高可用"]
        comboBox.inline = true
        comboBox.uniformWidth = uniform
        comboBox.width = comboBox.implicitWidth
        comboBox.currentIndex = 0
        compare(comboBox.implicitWidth, uniform, "短值也吃统一宽")
        compare(comboBox.popup.width, comboBox.width, "弹层与盒同宽，不割裂")
        // 箭头钉盒内右缘：值与箭头之间留统一宽的空档（字段形状）。
        compare(comboBox.indicator.x,
                comboBox.width - comboBox.indicator.width - Theme.space1)
        comboBox.currentIndex = 1
        compare(comboBox.implicitWidth, uniform, "换选择不跳宽")
        comboBox.currentIndex = 0
        // 收缩到比自然宽还窄时箭头仍钉内右缘，值省略让位箭头槽。
        comboBox.width = comboBox.leftPadding + Theme.indicatorSize + Theme.space1 * 2
        compare(comboBox.indicator.x,
                comboBox.width - comboBox.indicator.width - Theme.space1)
        comboBox.uniformWidth = 0
        comboBox.inline = false
        comboBox.model = savedModel
        comboBox.width = savedWidth

        formatSelect.uniformWidth = uniform
        // 字母序在前的菜单几何测试把 width 静态写过（脱离 implicit 默认绑定），这里对齐回来。
        formatSelect.width = formatSelect.implicitWidth
        compare(formatSelect.implicitWidth, uniform, "格式与类型/档位同宽")
        compare(formatSelect.menu.width, formatSelect.width, "格式菜单与盒同宽")
        compare(formatSelect.chevron.x,
                formatSelect.summaryLabel.parent.width - formatSelect.chevron.width,
                "格式箭头钉盒内右缘")
        formatSelect.summary = "MP4"
        compare(formatSelect.implicitWidth, uniform, "摘要换短不跳宽")
        compare(formatSelect.chevron.x,
                formatSelect.summaryLabel.parent.width - formatSelect.chevron.width)
        formatSelect.summary = "保持原样"
        formatSelect.uniformWidth = 0
        formatSelect.width = formatSelect.implicitWidth
    }

    // 点击开就地菜单，两个子菜单（封装 ▸ / 编码 ▸），当前项打勾；
    // 弹层照 ComboBox 弹层契约（宽度铺满盒子、第一项默认高亮，票 19 定案）。
    function test_format_select_opens_menu_with_submenus() {
        var menu = formatSelect.menu
        compare(menu.width, Math.max(formatSelect.width, Theme.selectPopupMinWidth))
        compare(menu.x, 0)
        compare(menu.overlap, 0)
        compare(menu.topMargin, Theme.space2)
        compare(menu.bottomMargin, Theme.space2)

        // 盒宽窄于可读下限时弹层不跟着缩：菜单项全文（勾槽/箭头槽）要 100。
        var wideWidth = formatSelect.width
        formatSelect.width = 60
        compare(menu.width, Theme.selectPopupMinWidth)
        formatSelect.width = wideWidth
        compare(menu.width, Math.max(wideWidth, Theme.selectPopupMinWidth))

        formatSelect.clicked()
        tryVerify(function () { return menu.visible })
        verify(!formatSelect.hintTooltip.visible, "菜单开着时悬停提示不许盖住第一项")
        compare(menu.count, 2)
        compare(menu.currentIndex, 0, "打开时第一项默认高亮")
        verify(menu.itemAt(0).highlighted)

        // 两个子菜单父项都带 subMenu（Menu 的 contentData 收到子 Menu 时挂上）。
        var containerItem = menu.itemAt(0)
        var codecItem = menu.itemAt(1)
        verify(containerItem.subMenu !== null, "封装格式必须带子菜单")
        verify(codecItem.subMenu !== null, "编码格式必须带子菜单")
        compare(containerItem.text, "封装格式", "父项文字取自子菜单 title")
        compare(containerItem.subMenu.count, 3)
        compare(codecItem.subMenu.count, 3)
        // 当前项打勾：containerIndex=0 → 子菜单第一项 checked。
        verify(containerItem.subMenu.itemAt(0).checkable)
        verify(containerItem.subMenu.itemAt(0).checked)
        verify(!containerItem.subMenu.itemAt(1).checked)
        // 勾的槽位不许被覆写挤掉（票 22 样张人审抓到：leftPadding=space3 把勾画到文字底下）。
        compare(containerItem.subMenu.itemAt(0).leftPadding,
                Theme.space2 + Theme.indicatorSize)
        // 容器=保持原样时编码子菜单灰掉（没有目标容器，编码无从附着）。
        verify(!codecItem.enabled, "保持原样时编码子菜单必须灰掉")

        // 选了目标容器，编码子菜单亮回来。
        formatSelect.containerIndex = 1
        tryVerify(function () { return codecItem.enabled })
        formatSelect.containerIndex = 0
        menu.close()
        tryVerify(function () { return !menu.visible })
    }

    // 子菜单项点下去把下标递出来（选择归会话，控件只发信号）。
    function test_format_select_submenu_emits_choice() {
        containerChoiceSpy.clear()
        formatSelect.clicked()
        tryVerify(function () { return formatSelect.menu.visible })
        var containerMenu = formatSelect.menu.itemAt(0).subMenu
        containerMenu.itemAt(2).triggered()
        compare(containerChoiceSpy.count, 1)
        compare(containerChoiceSpy.signalArguments[0][0], 2)
        formatSelect.menu.close()
    }

    // 灰掉态：disabledReason 非空 → 盒子点不开、字走 fg.disabled（与档位灰掉项同一档用色）。
    // 灰掉走 interactive 不走 enabled（enabled 假会连悬停一起杀，tooltip 出不来）。
    function test_format_select_disabled_state() {
        formatSelect.disabledReason = "缺少 ffmpeg"
        tryVerify(function () { return !formatSelect.interactive })
        verify(formatSelect.enabled, "盒子保持 enabled，悬停与 tooltip 才活得下来")
        verify(Qt.colorEqual(formatSelect.summaryLabel.color, Theme.fgDisabled))
        verify(Qt.colorEqual(formatSelect.chevron.color, Theme.fgDisabled))
        formatSelect.clicked()
        verify(!formatSelect.menu.visible, "灰掉盒子点不开菜单")
        formatSelect.disabledReason = ""
        tryVerify(function () { return formatSelect.interactive })
    }

    // 灰掉盒子的原因 tooltip：文案与灰掉语义机器验；悬停送达那半留真窗口真鼠标
    // （本环境合成 hover 不送达活跃窗口以外的窗口，样张页「hover 未送达」警告同因）。
    function test_format_select_disabled_tooltip_shows_reason() {
        formatSelect.disabledReason = "缺少 ffmpeg"
        tryVerify(function () { return !formatSelect.interactive })
        verify(formatSelect.enabled, "盒子保持 enabled，悬停与 tooltip 才活得下来")
        compare(formatSelect.hintTooltip.text, "缺少 ffmpeg")
        formatSelect.disabledReason = ""
        tryVerify(function () { return formatSelect.interactive })
        compare(formatSelect.hintTooltip.text, "点击打开格式菜单")
    }

    // v0.3 票 06：类型=音频时同一颗格式盒换单级四项菜单（无子菜单），当前项打勾，
    // 点项把下标递出去；切回视频两级子菜单原样回来。弹层契约（铺满盒宽/可读下限/第一项高亮）不变。
    function test_format_select_audio_menu_single_level() {
        formatSelect.audioLabels = ["保持原样", "MP3", "M4A", "OGG"]
        formatSelect.audioIndex = 1
        formatSelect.summary = "MP3"
        formatSelect.audioMode = true

        formatSelect.clicked()
        var menu = formatSelect.menu
        tryVerify(function () { return menu.visible })
        compare(menu.width, Math.max(formatSelect.width, Theme.selectPopupMinWidth))
        compare(menu.count, 4, "音频菜单单级四项，无子菜单")
        compare(menu.currentIndex, 0, "打开时第一项默认高亮")
        verify(menu.itemAt(0).subMenu === null, "音频项不带子菜单")
        verify(menu.itemAt(1).checkable)
        verify(menu.itemAt(1).checked, "audioIndex=1 → MP3 打勾")
        verify(!menu.itemAt(0).checked)
        compare(menu.itemAt(3).text, "OGG")

        audioChoiceSpy.clear()
        menu.itemAt(2).triggered()
        compare(audioChoiceSpy.count, 1)
        compare(audioChoiceSpy.signalArguments[0][0], 2)
        menu.close()
        tryVerify(function () { return !menu.visible })

        // 切回视频：生效菜单换回两级子菜单，契约一字不动。
        formatSelect.audioMode = false
        formatSelect.clicked()
        tryVerify(function () { return formatSelect.menu.visible })
        compare(formatSelect.menu.count, 2)
        verify(formatSelect.menu.itemAt(0).subMenu !== null)
        formatSelect.menu.close()
        tryVerify(function () { return !formatSelect.menu.visible })
    }

    // 子菜单箭头（票 22）：带 subMenu 的项才画右箭头，普通项（票 04 出处菜单）零回归。
    function test_menu_item_submenu_arrow() {
        // 菜单不开，项的祖先不上屏，visible 读回的是有效可见性（恒假）——先开。
        submenuHost.open()
        tryVerify(function () { return submenuHost.visible })
        var parentItem = submenuHost.itemAt(0)
        verify(parentItem.subMenu !== null)
        var arrow = findGlyph(parentItem, Theme.iconChevronRight)
        verify(arrow !== null, "带子菜单的项必须有右箭头")
        verify(arrow.visible)
        verify(Qt.colorEqual(arrow.color, Theme.fgMuted))
        // 箭头占一格右边距：文字不压到箭头上。
        compare(parentItem.rightPadding,
                Theme.space2 + Theme.indicatorSize + Theme.space1)
        submenuHost.close()

        // 出处菜单那三种项都没有子菜单，箭头不出现，右边距也不变。
        verify(menuItemRest.subMenu === null)
        verify(findGlyph(menuItemRest, Theme.iconChevronRight) === null
               || !findGlyph(menuItemRest, Theme.iconChevronRight).visible)
        compare(menuItemRest.rightPadding, Theme.space2)
        compare(menuItemChecked.rightPadding, Theme.space2)
    }

    // 转换两态的行内文案（票 22）：等待转换 / 转换中 x% / 转换中…，下载按钮让位。
    function test_entry_row_conversion_states() {
        verify(findText(convertRowWaiting, "等待转换") !== null, "等待转换态要显「等待转换」")
        verify(findText(convertRowPercent, "转换中 42%") !== null, "转换中态要显百分比")
        verify(findText(convertRowIndeterminate, "转换中…") !== null, "探不到时长只显「转换中…」")
        // 三态都不再显下载按钮（与下载中同一条理由：已经在路上了）。
        verify(findText(convertRowWaiting, "下载") === null)
        verify(findText(convertRowPercent, "下载") === null)
    }

    // ---- v0.3 票 09：行内暂停/恢复/取消 ----

    // 行的缩略图（认 source + progress + durationText 三个属性都在的那个子项）。
    function thumbnailOf(row) {
        for (var i = 0; i < row.children.length; ++i) {
            var c = row.children[i]
            if (c.source !== undefined && c.progress !== undefined && c.durationText !== undefined)
                return c
        }
        return null
    }

    function test_web_recovery_for_failed_and_paused_web_tasks() {
        const row = overlayRowPending
        try {
            row.downloadState = "failed"
            verify(!row.recoveryButton.visible)
            row.recoveryKey = "web-1"
            verify(row.recoveryButton.visible)
            row.recoveryButton.click()
            compare(recoverySpy.count, 1)
            compare(recoverySpy.signalArguments[0][0], "web-1")
            row.downloadState = "paused"
            row.missingSource = true
            verify(row.recoveryButton.visible)
            row.playlist = true
            compare(row.recoveryButton.text, "提供 M3U8 地址")
            row.downloadState = "queued"
            verify(!row.recoveryButton.visible)
        } finally {
            row.downloadState = "pending"
            row.recoveryKey = ""
            row.missingSource = false
            row.playlist = false
            recoverySpy.clear()
        }
    }

    function test_entry_row_pause_resume_states() {
        // 下载中（支持）：速度文字 + 暂停 + 取消并排常驻，下载按钮让位。
        verify(findText(pauseRowSupported, "1.2 MB/s") !== null)
        verify(pauseRowSupported.pauseButton.visible)
        verify(pauseRowSupported.cancelButton.visible)
        verify(pauseRowSupported.pauseButton.interactive)
        verify(findText(pauseRowSupported, "下载") === null)
        compare(thumbnailOf(pauseRowSupported).progress, 0.4)
        pauseSpy.clear()
        cancelSpy.clear()
        pauseRowSupported.pauseButton.clicked()
        compare(pauseSpy.count, 1)
        pauseRowSupported.cancelButton.clicked()
        compare(cancelSpy.count, 1)

        // 下载中（不支持）：两钮灰掉但保持 enabled（disabled 子树收不到悬停，票 22 先例），
        // 点击不递动作，tooltip 说原因。
        verify(pauseRowUnsupported.pauseButton.visible)
        verify(pauseRowUnsupported.cancelButton.visible)
        verify(pauseRowUnsupported.pauseButton.enabled)
        verify(!pauseRowUnsupported.pauseButton.interactive)
        verify(Qt.colorEqual(pauseRowUnsupported.pauseButton.contentItem.color, Theme.fgDisabled))
        verify(Qt.colorEqual(pauseRowUnsupported.cancelButton.contentItem.color, Theme.fgDisabled))
        compare(pauseRowUnsupported.pauseButton.hintTooltip.text, "此后端不支持断点续传")
        compare(pauseRowUnsupported.cancelButton.hintTooltip.text, "此后端暂不支持取消")
        unsupportedPauseSpy.clear()
        unsupportedCancelSpy.clear()
        pauseRowUnsupported.pauseButton.clicked()
        pauseRowUnsupported.cancelButton.clicked()
        compare(unsupportedPauseSpy.count, 0)
        compare(unsupportedCancelSpy.count, 0)

        // 已暂停：进度冻结当前百分比、「已暂停」占速度格、主按钮换「恢复」（位置照下载/重试
        // 不变）、取消常驻；暂停钮让位（没有进程可再杀）。
        verify(findText(pausedRow, "已暂停") !== null)
        var resumeText = findText(pausedRow, "恢复")
        verify(resumeText !== null)
        var resumeControl = resumeText.clicked !== undefined ? resumeText : resumeText.parent
        verify(!pausedRow.pauseButton.visible)
        verify(pausedRow.cancelButton.visible)
        compare(thumbnailOf(pausedRow).progress, 0.42)
        resumeSpy.clear()
        pausedCancelSpy.clear()
        resumeControl.clicked()
        compare(resumeSpy.count, 1)
        pausedRow.cancelButton.clicked()
        compare(pausedCancelSpy.count, 1)

        // 待下载行没有进程可杀：两钮都不出现。
        verify(!overlayRowPending.pauseButton.visible)
        verify(!overlayRowPending.cancelButton.visible)
    }

    // IconButton 的 interactive + hint（v0.3 票 09 基础层扩展，照票 22 格式盒先例）：
    // 灰掉走 interactive 不走 enabled，字形降 fg.disabled、焦点收掉、底不亮，tooltip 活得下来。
    function test_icon_button_interactive_and_hint() {
        iconButtonDemo.hint = "此后端不支持断点续传"
        iconButtonDemo.interactive = false
        verify(iconButtonDemo.enabled, "灰掉走 interactive 不走 enabled，悬停与 tooltip 才活得下来")
        verify(Qt.colorEqual(iconButtonDemo.contentItem.color, Theme.fgDisabled))
        compare(iconButtonDemo.focusPolicy, Qt.NoFocus)
        verify(!iconButtonDemo.background.interactive)
        compare(iconButtonDemo.hintTooltip.text, "此后端不支持断点续传")
        iconButtonDemo.interactive = true
        iconButtonDemo.hint = ""
        verify(Qt.colorEqual(iconButtonDemo.contentItem.color, Theme.fgMuted))
        compare(iconButtonDemo.focusPolicy, Qt.StrongFocus)
    }

    // ---- 票 23：dtk 卡配置段与全灰档位 ----

    // 按文字找输入框（TextField 有 cursorPosition，普通 Text 没有）：地址/key 两个框靠它认。
    function findFieldWithText(item, str) {
        for (var i = 0; i < item.children.length; ++i) {
            var c = item.children[i]
            if (c.text === str && c.cursorPosition !== undefined)
                return c
            var deep = findFieldWithText(c, str)
            if (deep)
                return deep
        }
        return null
    }

    function test_dtk_card_config_section() {
        var address = findFieldWithText(dtkCard, "http://127.0.0.1:8000")
        verify(address !== null, "dtk 卡要有服务地址输入框")
        verify(address.visible)
        verify(findFieldWithText(dtkCard, "test-key") !== null, "dtk 卡要有 API key 输入框")

        // 编辑地址把新值递出去（会话存 QSettings）。
        dtkAddressSpy.clear()
        address.editingFinished()
        compare(dtkAddressSpy.count, 1)

        // 测试连接按钮递信号（异步结论由会话接，这里只验入口）。
        var testButton = findText(dtkCard, "测试连接")
        verify(testButton !== null, "dtk 卡要有测试连接按钮")
        dtkTestSpy.clear()
        testButton.clicked()
        compare(dtkTestSpy.count, 1)

        // configKey 为 none 时整段不出现（另外三个后端没有可编辑的服务地址/key）。
        dtkCard.configKey = "none"
        tryVerify(function () { return !address.visible })
        dtkCard.configKey = "dtk"
        tryVerify(function () { return address.visible })
    }

    // 路由到 dtk 时质量阶梯全灰：每一项点不动，原因随项显示（票 06 既有逐项机制，
    // 与 douyin-downloader 灰档同款；不另加整盒 tooltip——档位盒还能打开看每项原因）。
    function test_dtk_tier_all_gray() {
        dtkTierSelect.popup.open()
        tryVerify(function () { return dtkTierSelect.popup.visible })
        var listView = dtkTierSelect.popup.contentItem
        // 弹层可见与 delegate 真建出来隔着一次布局：等第一项真渲染再逐项断言。
        tryVerify(function () { return listView.itemAtIndex(0) !== null })
        for (var i = 0; i < 5; ++i) {
            var delegate = listView.itemAtIndex(i)
            verify(delegate !== null, "第 " + i + " 项没渲染")
            verify(!delegate.enabled, "dtk 上下拉每一项都该灰掉")
            compare(delegate.detail, "dtk 下载没有质量参数")
        }
        dtkTierSelect.popup.close()
    }

    // 票 04：元数据附注与灰档原因同槽互斥（灰项不许换字），附注用色照元数据/禁用两档；
    // 增强模式弹层随最宽项撑开，非增强契约（max(盒宽, 可读下限)）一字不动。
    function test_tier_details_share_slot_and_popup_widens() {
        ticket04TierSelect.popup.open()
        tryVerify(function () { return ticket04TierSelect.popup.visible })
        var listView = ticket04TierSelect.popup.contentItem
        tryVerify(function () { return listView.itemAtIndex(0) !== null })
        for (var i = 0; i < 5; ++i) {
            var delegate = listView.itemAtIndex(i)
            verify(delegate !== null, "第 " + i + " 项没渲染")
            var detailText = delegate.contentItem.children[1]
            if (i === 3) {
                verify(!delegate.enabled, "灰档原因占槽时项仍灰")
                compare(delegate.detail, "抖音最高到 1440p")
                verify(Qt.colorEqual(detailText.color, Theme.fgDisabled))
            } else {
                verify(delegate.enabled)
                verify(delegate.detail.indexOf("AV01") >= 0, "可选项附注是元数据")
                verify(Qt.colorEqual(detailText.color, Theme.fgMuted))
            }
        }
        verify(ticket04TierSelect.popup.width
               > Math.max(ticket04TierSelect.width, Theme.selectPopupMinWidth),
               "增强弹层随最宽项撑开，附注不被裁")
        ticket04TierSelect.popup.close()
        compare(dtkTierSelect.popup.width,
                Math.max(dtkTierSelect.width, Theme.selectPopupMinWidth),
                "非增强弹层契约不动")
    }

    // v0.3 票 05：字幕下拉内联形与 FormatSelect 同款（无盒底无边框、值黑字、箭头常驻、
    // 焦点环），摘要从外面喂。
    function test_subtitle_select_inline_shape() {
        compare(subtitleSelect.implicitHeight, Theme.controlHeight)
        verify(subtitleSelect.implicitWidth < Theme.controlImplicitWidth,
               "内联式按内容自然宽")
        verify(subtitleSelect.activeFocusOnTab, "字幕下拉必须能 Tab 聚焦")

        var surface = subtitleSelect.background
        verify(Qt.colorEqual(surface.color, Theme.transparent), "内联式无盒底")
        verify(Qt.colorEqual(surface.border.color, Theme.borderTransparent), "内联式无边框")
        compare(surface.radius, Theme.radiusMd)

        compare(subtitleSelect.summaryLabel.text, "英语")
        verify(Qt.colorEqual(subtitleSelect.summaryLabel.color, Theme.fgDefault), "值是黑字")
        compare(subtitleSelect.chevron.text, Theme.iconChevronDown)
        verify(subtitleSelect.chevron.visible, "下拉箭头必须常驻")
        verify(Qt.colorEqual(subtitleSelect.chevron.color, Theme.fgMuted))

        subtitleSelect.forceActiveFocus(Qt.TabFocusReason)
        tryVerify(function () { return subtitleSelect.visualFocus })
        tryVerify(function () { return surface.ring.opacity === 1 })
        subtitleSelect.focus = false
        tryVerify(function () { return !subtitleSelect.visualFocus })
    }

    // 多选弹层：当前项打勾、弹层宽度兜住最宽项与可读下限、勾一项把下标与目标态递出去
    // 且弹层不关（多选要连着勾，自管弹层没有项点击自动关闭语义）；
    // 弹层开着时悬停提示不许盖住第一项。
    function test_subtitle_select_menu_checks_and_stays_open() {
        var popup = subtitleSelect.popup
        subtitleSelect.clicked()
        tryVerify(function () { return popup.visible })
        verify(!subtitleSelect.hintTooltip.visible, "弹层开着时悬停提示不许盖住第一项")
        var list = popup.contentItem
        tryVerify(function () { return list.itemAtIndex(0) !== null })
        tryVerify(function () { return list.itemAtIndex(1) !== null })
        compare(list.count, 3)
        verify(popup.width >= Theme.selectPopupMinWidth)
        verify(popup.width > Math.max(subtitleSelect.width, Theme.selectPopupMinWidth),
               "弹层兜住最宽语言项，不省略")

        var item0 = list.itemAtIndex(0)
        var item1 = list.itemAtIndex(1)
        verify(!item0.isChecked)
        verify(item1.isChecked, "勾着的那项打勾")
        compare(item0.leftPadding, Theme.space2 + Theme.indicatorSize,
                "勾的槽位不许被挤掉")

        subtitleToggleSpy.clear()
        item0.clicked()
        compare(subtitleToggleSpy.count, 1)
        compare(subtitleToggleSpy.signalArguments[0][0], 0)
        compare(subtitleToggleSpy.signalArguments[0][1], true, "没勾的项递「勾上」")
        verify(popup.visible, "勾一项不关弹层")

        item1.clicked()
        compare(subtitleToggleSpy.signalArguments[1][1], false, "勾着的项递「取消」")
        verify(popup.visible)

        popup.close()
        tryVerify(function () { return !popup.visible })
    }
}

import QtQuick
import QtQuick.Dialogs
import QtQuick.Templates as T
import QtQuick.Window

// 工具条「保存位置」下拉（ui.md 屏幕骨架 12，票 19 建、同日用户四次验收反馈定型；
// v0.3 票 02 改内联文字式）：无盒底无边框、路径等宽中间省略 + 常驻下拉箭头，
// 悬停/按压走 invisible 底纹，点击 / Enter / 空格就地展开菜单
// （换目录… / 打开库目录）。四次反馈的账：纯路径静置与只读文本无异→加箭头改下拉；
// 透明底加箭头仍不够明显→盒子照 ComboBox 的标准底；弹层与旁边两颗下拉的弹层
// 样式/动画/默认聚焦不一致→弹层照 ComboBox 弹层的契约（见下方 Menu 实例）。
// 票 02 反转盒子那一轮：四颗下拉统一内联（对齐 4KVD+），「够不够明显」由常驻箭头
// 与悬停底纹承担，弹层契约原样保留。
// 换目录走与设置窗同一个 FolderDialog 语义，改同一份全局状态（QSettings library/directory）；
// 主窗与解析窗各摆一份，镜像关系与类型/档位两颗下拉相同（ADR-0011 的「只读」条款随票 19 修订）。
//
// session 用 var：OctoGrab.UI 不 import 应用模块（方向反了会成环），与 ResolveWindow 同一个分工。
T.AbstractButton {
    id: control

    property var session

    readonly property alias pathLabel: pathText
    readonly property alias chevron: chevronGlyph
    readonly property alias menu: locationMenu

    text: session ? session.libraryDirectory : ""
    // 与 ComboBox/FormatSelect 同款显式公式：Control 默认隐式宽不吃自定义 contentItem
    // 的隐式宽（实测 0），动态 preferred 靠它才等于路径自然宽。
    implicitWidth: Math.max(implicitBackgroundWidth + leftInset + rightInset,
                            implicitContentWidth + leftPadding + rightPadding)
    implicitHeight: Theme.controlHeight
    leftPadding: Theme.space1
    rightPadding: Theme.space1
    verticalPadding: 0

    onClicked: locationMenu.open()

    // AbstractButton 只认空格不认回车（真窗口实测），契约承诺的是 Enter/空格都打开。
    Keys.onReturnPressed: clicked()
    Keys.onEnterPressed: clicked()

    // contentItem 声明在 background 之前：Control 不按 z 排它的两部分（与 ProvenanceBadge 同一条坑）。
    // 容器用 Item 不用 Row（Row 隐式宽取子项实际宽，与摘要宽绑父宽成环）。
    // 箭头紧跟路径文本而不是钉组右缘：组 fillWidth 吃收缩，但视觉上箭头是值的一部分
    // （4KVD+ 参考图形状）；窄窗时路径中间省略、箭头仍跟着省略后的文本。
    contentItem: Item {
        implicitWidth: pathText.implicitWidth + Theme.space1 + chevronGlyph.implicitWidth
        implicitHeight: Theme.controlHeight

        Text {
            id: pathText

            anchors.left: parent.left
            anchors.verticalCenter: parent.verticalCenter
            width: Math.min(implicitWidth, parent.width - chevronGlyph.width - Theme.space1)
            height: control.height
            text: control.text
            color: control.enabled ? Theme.fgDefault : Theme.fgDisabled
            font.family: Theme.fontFamilyMono
            font.pixelSize: Theme.fontSizeMeta
            font.weight: Theme.fontWeightRegular
            // 中英混排开 contextFontMerging（契约）；等宽行里的中文落 SimSun 是已知且接受的
            // （ui.md 字体表）——合并开关改不了 Han 的回退落点，这里不假装能。
            font.contextFontMerging: true
            elide: Text.ElideMiddle
            verticalAlignment: Text.AlignVCenter
            lineHeightMode: Text.FixedHeight
            lineHeight: Theme.lineHeightMeta
        }

        Text {
            id: chevronGlyph

            anchors.left: pathText.right
            anchors.leftMargin: Theme.space1
            anchors.verticalCenter: parent.verticalCenter
            height: control.height
            text: Theme.iconChevronDown
            color: control.enabled ? Theme.fgMuted : Theme.fgDisabled
            font.family: Theme.fontFamilyIcon
            font.pixelSize: Theme.fontSizeMeta
            verticalAlignment: Text.AlignVCenter
        }
    }

    // 内联式透明底（v0.3 票 02）：与旁边三颗下拉同款 invisible 悬停底纹 + 焦点环。
    background: ControlSurface {
        cornerRadius: Theme.radiusMd
        fill: Theme.transparent
        fillHover: Theme.buttonInvisibleBgHover
        fillActive: Theme.buttonInvisibleBgActive
        edge: Theme.borderTransparent
        hovered: control.hovered
        pressed: control.down
        interactive: control.enabled
        focused: control.visualFocus
    }

    HoverHandler {
        cursorShape: Qt.PointingHandCursor
    }

    // 弹层照旁边两颗下拉的 ComboBox 弹层契约（用户第四次验收反馈）：宽度铺满盒子、
    // 左对齐、贴不下翻到上方、上下边距 space2、打开时第一项带默认高亮。
    // 动画与高亮底色本就是 Menu 与 ComboBox 同一套取值（base opacity 淡入淡出、
    // rowHover 与 buttonInvisibleBgHover 同值），不用动。
    Menu {
        id: locationMenu

        // 翻转判定与 ComboBox.qml 的 popup 同一段：窗口还没建好时照原样贴下面。
        readonly property real controlBottomInWindow: control.Window
            ? control.mapToItem(control.Window.contentItem, 0, control.height).y : 0
        readonly property bool fitsBelow: !control.Window
            || controlBottomInWindow + Theme.space1 + height
               <= control.Window.height - bottomMargin

        width: control.width
        x: 0
        y: fitsBelow ? control.height + Theme.space1 : -height - Theme.space1
        overlap: 0
        topMargin: Theme.space2
        bottomMargin: Theme.space2

        // ComboBox 打开时当前项带高亮；动作菜单没有「选中项」，等价物是第一项。
        onAboutToShow: {
            currentIndex = 0
            // 提示与菜单同 y 开：菜单开着时提示盖住第一项（v0.3 票 02 真窗口抓到）。
            hintDelay.stop()
            hint.visible = false
        }

        MenuItem {
            text: qsTr("换目录…")
            // ComboBox 的下拉项是 Basic.ItemDelegate（默认 padding 12），文字左边界对齐它。
            leftPadding: Theme.space3
            rightPadding: Theme.space3
            onTriggered: {
                // 已经指着某个目录就从那里开始选（与设置窗 douyin 卡同一个做法）。
                if (control.session && control.session.libraryDirectory.length > 0)
                    folderDialog.currentFolder = "file:///" + control.session.libraryDirectory.replace(/\\/g, "/")
                folderDialog.open()
            }
        }

        MenuItem {
            text: qsTr("打开库目录")
            leftPadding: Theme.space3
            rightPadding: Theme.space3
            onTriggered: if (control.session) control.session.openLibraryDirectory()
        }
    }

    LibraryChangeDialog {
        id: libraryChange
        session: control.session
    }

    FolderDialog {
        id: folderDialog

        onAccepted: {
            if (control.session)
                libraryChange.request(control.session.libraryFolderPath(selectedFolder))
        }
    }

    ToolTip {
        id: hint

        text: qsTr("点击打开保存位置菜单")
        x: 0
        y: control.height + Theme.space1
    }

    // 悬停半秒才出提示：鼠标扫过工具条时不该闪一路提示（平台惯例 500ms）。
    Timer {
        id: hintDelay

        interval: 500
        onTriggered: hint.visible = true
    }

    onHoveredChanged: {
        if (hovered && !locationMenu.visible) {
            hintDelay.restart()
        } else {
            hintDelay.stop()
            hint.visible = false
        }
    }
}

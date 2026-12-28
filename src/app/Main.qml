import QtQuick
import QtQuick.Layouts
import QtQuick.Window
import QtQuick.Templates as T
import OctoGrab.UI

// 不 import QtQuick.Controls：它和 OctoGrab.UI 都提供 Button / TextField / ComboBox 等同名类型，
// 两个都 import 会让每一次使用都撞上二义性。窗口用 QtQuick 自己的 Window（契约不做菜单栏，
// 也就不需要 ApplicationWindow 的那几个槽），ScrollBar 的附加属性走 Templates——
// 与 src/ui/ComboBox.qml 同一个做法。
Window {
    id: window

    width: 1280
    height: 800
    visible: true
    title: qsTr("OctoGrab")
    color: Theme.canvasDefault

    // 同一次确认覆盖队列和未提交的网页选择。只有保存完成后才结束网页会话。
    onClosing: function(event) {
        event.accepted = exitDialog.requestClose()
        if (!event.accepted)
            return
        web.item?.shutdown()
        Qt.quit()
    }

    QueueExitDialog {
        id: exitDialog
        session: app
        chosen: web.item?.chosen ?? 0
        episodeCount: web.item?.episodes.pending ?? 0
        onSaved: window.close()
        onBackgroundRequested: {
            app.hideSettingsWindow()
            app.hideResolveWindow()
            window.hide()
        }
    }

    function showQueue() {
        if (web.opened)
            web.fold()
        searchField.clear()
        app.entries.queueFilter = 0
        categories.currentIndex = 1
    }

    function restoreWindow() {
        if (window.visibility === Window.Minimized)
            window.showNormal()
        else if (!window.visible)
            window.show()
        window.raise()
        window.requestActivate()
    }

    function showWeb(address = "", key = "") {
        restoreWindow()
        web.expand()
        web.item.present(address, key)
    }

    AppSession {
        id: app
        onTrayOpenRequested: function(viewQueue) {
            window.restoreWindow()
            if (viewQueue)
                window.showQueue()
        }
        onTrayExitRequested: {
            if (exitDialog.requestClose(true))
                window.close()
            else
                window.restoreWindow()
        }
    }

    function recoverVideo(key) {
        const info = app.webRecoveryInfo(key)
        if (info.playlist) {
            playlistDialog.taskKey = key
            playlistDialog.paused = info.paused
            playlistDialog.open()
        } else {
            showWeb(info.page || "", key)
        }
    }

    Dialog {
        id: playlistDialog
        anchors.centerIn: parent
        title: qsTr("提供 M3U8 地址")
        property string taskKey
        property bool paused
        property string error
        onOpened: playlistAddress.forceActiveFocus()
        onClosed: {
            playlistAddress.clear()
            error = ""
        }
        contentItem: ColumnLayout {
            spacing: Theme.space3
            Text {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: Theme.fgDefault
                font.pixelSize: Theme.fontSizeBody
                lineHeightMode: Text.FixedHeight
                lineHeight: Theme.lineHeightBody
                text: playlistDialog.paused
                      ? qsTr("请粘贴原视频的新地址。任务会保持暂停，恢复时按原参数从头下载。")
                      : qsTr("请粘贴原视频的新地址。确认后将按原参数从头下载。")
            }
            TextField {
                id: playlistAddress
                Layout.fillWidth: true
                echoMode: TextInput.Password
                placeholderText: qsTr("https://…/index.m3u8")
                onTextEdited: playlistDialog.error = ""
            }
            Text {
                Layout.fillWidth: true
                visible: !!text
                text: playlistDialog.error
                color: Theme.dangerFg
                font.pixelSize: Theme.fontSizeMeta
                lineHeightMode: Text.FixedHeight
                lineHeight: Theme.lineHeightMeta
                wrapMode: Text.Wrap
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Button { text: qsTr("取消"); onClicked: playlistDialog.reject() }
                Button {
                    role: Button.Primary
                    text: playlistDialog.paused ? qsTr("更新地址") : qsTr("从头下载")
                    enabled: !!playlistAddress.text.trim()
                    onClicked: {
                        playlistDialog.error = app.replacePlaylist(playlistDialog.taskKey, playlistAddress.text)
                        if (!playlistDialog.error)
                            playlistDialog.accept()
                    }
                }
            }
        }
    }

    readonly property bool inQueue: app.categoryIndex === 1
    // 合集浏览两级视图栈（v0.6 票 06）：「播放列表」「频道」tab 默认显示合集实体行，
    // 点进去是详情（复用条目行 + 搜索 + 排序 + 返回导航）。其余 tab 形态不动。
    readonly property bool inCollectionTab: app.categoryIndex === 4 || app.categoryIndex === 5
    readonly property bool inCollectionDetail: inCollectionTab && app.collectionDetailActive
    readonly property bool inCollectionList: inCollectionTab && !app.collectionDetailActive

    QueueDiscardDialog {
        id: discardDialog
        actions: app.queueActions
    }

    // 解析窗（票 18，ADR-0011）：合集解析结果的唯一住所，非模态、关即藏。
    // 显隐 / 芯片 / 置前的状态机在 AppSession，这里只给它主窗口引用（打开时居中于它）。
    // 窗体对象常驻：藏只是 visible=false，批次视图的滚动等状态留在窗体里；
    // 批次与勾选本来就在 AppSession 的模型里，跨重启不保留。
    ResolveWindow {
        onWebRequested: window.showWeb(app.failedResolveUrl())
        session: app
        hostWindow: window
    }

    // 设置窗（v0.2 票 02）：设置的唯一住所，主窗推入式设置页随票退役。
    // 与解析窗同一包语义：非模态、关即藏、开时居中于主窗；显隐与分类选中态在 AppSession。
    // 设置窗开着时主窗照常可用（非模态），所以主区没有 enabled 门禁。
    SettingsWindow {
        id: settingsWindow

        session: app
        hostWindow: window
    }

    // 搜索词归会话持有，框 text 不绑 app.searchText（用户一输入绑定就破，照解析窗先例）：
    // 会话清词（进出合集详情，v0.6 票 06）时经信号回写框，输入经 onTextChanged 上交。
    Connections {
        target: app
        function onSearchTextChanged() {
            searchField.text = app.searchText
        }
    }

    // ui.md 无障碍：Ctrl+V 直接触发粘贴（v0.2 票 01，等于点「粘贴链接」）。
    // 搜索框聚焦时不抢——那一下是真粘贴进搜索框。设置窗非模态、有自己的焦点域，
    // 主窗这份快捷键不再因设置而禁。
    Shortcut {
        sequence: "Ctrl+V"
        enabled: !web.showing && !searchField.activeFocus && !playlistDialog.visible && !exitDialog.visible
        onActivated: {
            if (pasteButton.enabled)
                app.pasteAndResolve()
        }
    }

    // Ctrl+F 聚焦搜索。已经聚焦时再按一次全选，方便直接换一个新词。
    Shortcut {
        sequence: "Ctrl+F"
        enabled: !web.showing && !playlistDialog.visible && !exitDialog.visible
        onActivated: {
            searchField.forceActiveFocus()
            searchField.selectAll()
        }
    }

    // ui.md 无障碍：Ctrl+, 打开设置窗（幂等开 + 置前）；设置窗持有键盘焦点时同一个键是
    // 藏窗——老肌肉记忆「来回切」的精神保留。全应用只注册这一份应用作用域快捷键，按
    // activeFocusItem 分岔：嵌套 Window 的激活上报不可靠（Window.active 藏后仍 true、
    // focusWindow 不跟实际焦点走，真窗口日志实测；票 18 解析窗 Ctrl+F 同款根因），
    // 而 activeFocusItem 由真焦点进出事件置/清，不经过那条坏上报。两窗都无焦点项
    // （用户在别的程序里）时不动作。
    Shortcut {
        sequence: "Ctrl+,"
        enabled: !exitDialog.visible
        context: Qt.ApplicationShortcut
        onActivated: {
            if (settingsWindow.activeFocusItem)
                app.hideSettingsWindow()
            else if (window.activeFocusItem)
                app.showSettingsWindow()
        }
    }

    // 页面级标签。字号五档、行高五档、字体族与混排开关每条都要写一遍，
    // 所以在这个文件里收成一个内联部件。它是 Main.qml 私有的，不进 OctoGrab.UI：
    // 基础层的内部件由票 10 建，别的票不往上添。
    component MetaLabel: Text {
        color: Theme.fgMuted
        font.pixelSize: Theme.fontSizeBody
        font.weight: Theme.fontWeightRegular
        font.contextFontMerging: true
        font.features: Theme.fontFeaturesTabular
        verticalAlignment: Text.AlignVCenter
        lineHeightMode: Text.FixedHeight
        lineHeight: Theme.lineHeightBody
    }

    ColumnLayout {
        id: page

        enabled: !web.showing
        anchors.fill: parent
        spacing: 0

        // ---- 工具条：粘贴链接 / 智能模式 / 类型 / 档位 / 格式 / 保存位置 ----
        //
        // 粘贴入口是工具条最左端的一颗按钮（v0.2 票 01 反转骨架 1 的常驻输入框定案）：
        // 读剪贴板、提取第一条链接、走既有解析链路，一键流程优先，就地修复让位。
        // 「智能模式」紧跟按钮——它管的就是按钮那一下的行为，摆在一起关系最直白。
        Rectangle {
            id: toolbar

            Layout.fillWidth: true
            Layout.preferredHeight: Theme.controlHeight + Theme.space3 * 2
            color: Theme.canvasSubtle

            // 三颗下拉统一宽（2026-12-13 定案）：取三颗最宽候选而不是当前值自然宽，
            // 余量仍落保存位置组；解析窗镜像同一算法（ResolveWindow）。
            readonly property real selectWidth: Theme.toolbarSelectWidth(
                [app.mediaTypeLabels, app.qualityTierLabels,
                 app.formatContainerLabels, app.formatAudioLabels])

            // 分层靠 1px border.default 与 canvas 亮度差，不出阴影（ui.md 阴影一节）。
            Rectangle {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                height: Theme.borderWidth
                color: Theme.borderDefault
            }

            // 右端给设置和嗅探入口留出固定空间。窄窗下其余工具可以横向滚动。
            Flickable {
                id: toolbarStrip
                anchors.fill: parent
                anchors.leftMargin: Theme.space4
                anchors.rightMargin: Theme.space4 + Theme.hitAreaToolbar + settingsButton.width + Theme.space2 * 2
                contentWidth: toolbarItems.width
                contentHeight: height
                boundsBehavior: Flickable.StopAtBounds
                clip: true
                T.ScrollBar.horizontal: ScrollBar {
                    policy: toolbarStrip.contentWidth > toolbarStrip.width
                            ? T.ScrollBar.AsNeeded : T.ScrollBar.AlwaysOff
                }
            }

            RowLayout {
                id: toolbarItems
                parent: toolbarStrip.contentItem
                width: Math.max(toolbarStrip.width, Layout.minimumWidth)
                height: toolbarStrip.height
                spacing: Theme.space2

                Button {
                    id: pasteButton

                    role: Button.Primary
                    // 可用性不看剪贴板内容（不监听、不点不读）：空剪贴板点了才报 notice。
                    text: qsTr("粘贴链接")
                    enabled: app.ytdlpReady
                    onClicked: app.pasteAndResolve()
                }

                IconButton {
                    id: pasteOptions
                    glyph: Theme.iconChevronDown
                    text: qsTr("粘贴选项")
                    hint: text
                    onClicked: pasteMenu.open()
                    Menu {
                        id: pasteMenu
                        y: pasteOptions.height + Theme.space1
                        MenuItem {
                            text: qsTr("网页视频嗅探…")
                            onTriggered: window.showWeb(app.clipboardUrl())
                        }
                    }
                }

                // 「智能模式」常驻开关（票 16，ui.md 屏幕骨架 9；v0.3 票 03 从勾选框升级为
                // 灯泡 Switch，对齐 4KVD+）。它管的就是粘贴那一下的行为，紧跟按钮关系最直白。
                // 它是直下唯一的开关，也是它唯一的逃生门——关掉，行上「出处」那一格的
                // 覆盖入口才回得来。灯泡是领域装饰，基础层 Switch 不带领域知识。
                RowLayout {
                    Layout.alignment: Qt.AlignVCenter
                    spacing: Theme.space1

                    Text {
                        Layout.alignment: Qt.AlignVCenter
                        text: Theme.iconLightbulb
                        font.family: Theme.fontFamilyIcon
                        font.pixelSize: Theme.fontSizeSection
                        color: app.smartMode ? Theme.successFg : Theme.fgMuted
                    }

                    Switch {
                        // 工具条按钮那一档的命中区下限（ui.md 无障碍：32×32）。Switch 自己的
                        // implicitHeight 走图标按钮那一档（24），在工具条上撑到 32 才够点。
                        Layout.preferredHeight: Theme.hitAreaToolbar
                        text: qsTr("智能模式")
                        checked: app.smartMode
                        onToggled: app.setSmartMode(checked)
                    }
                }

                MetaLabel {
                    text: qsTr("类型")
                    Layout.leftMargin: Theme.space3
                }

                // 档位下拉（TierSelect 归票 06）。选中项以会话为准而不是控件自己记着：
                // 粘进来的链接换了一个后端，灰掉的档会被改到能用的那一个上，
                // 原因就在下拉里那一项后面（ui.md 的 fg.disabled 那一档用色）。
                TierSelect {
                    labels: app.mediaTypeLabels
                    reasons: app.mediaTypeReasons
                    selected: app.mediaTypeIndex
                    uniformWidth: toolbar.selectWidth
                    onChosen: function (index) { app.setMediaType(index) }
                }

                MetaLabel {
                    text: qsTr("档位")
                    Layout.leftMargin: Theme.space3
                }

                TierSelect {
                    labels: app.qualityTierLabels
                    reasons: app.qualityReasons
                    selected: app.qualityTierIndex
                    uniformWidth: toolbar.selectWidth
                    onChosen: function (index) { app.setQualityTier(index) }
                }

                // 格式下拉（票 22，ADR-0014）：封装与编码两维，默认保持原样。
                // 选择归会话持有（与档位同一个分工），灰掉原因由会话叠好递进来。
                MetaLabel {
                    text: qsTr("格式")
                    Layout.leftMargin: Theme.space3
                }

                FormatSelect {
                    containerLabels: app.formatContainerLabels
                    codecLabels: app.formatCodecLabels
                    containerIndex: app.formatContainerIndex
                    codecIndex: app.formatCodecIndex
                    audioMode: app.formatAudioMode
                    audioLabels: app.formatAudioLabels
                    audioIndex: app.formatAudioIndex
                    summary: app.formatSummary
                    disabledReason: app.formatEnabled ? "" : app.formatReason
                    uniformWidth: toolbar.selectWidth
                    onContainerChosen: function (index) { app.setFormatContainer(index) }
                    onCodecChosen: function (index) { app.setFormatCodec(index) }
                    onAudioChosen: function (index) { app.setFormatAudio(index) }
                }

                // 保存位置可点换目录（票 19）；yt-dlp 路径不在工具条显示——设置窗状态卡有「现在生效的是」，
                // 摆在这里只是多一条没人读的路径。留下的是缺 yt-dlp 的内联提示：
                // 找不到时「粘贴链接」按钮直接禁用，没有这一行就没人解释为什么。
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.space2

                    MetaLabel {
                        text: qsTr("保存位置")
                        Layout.leftMargin: Theme.space3
                        Layout.alignment: Qt.AlignRight
                    }

                    SaveLocationPath {
                        // 宽随路径内容动态（2026-12-13 二轮定案）：fillWidth 但封顶
                        // implicitWidth——有余量时只长到内容宽（再多归 spacer），
                        // 紧张时作为 fill 项先让位收缩到 120（非 fill 项不参与收缩，
                        // 实测会把齿轮推出窗），中间省略后还读得出盘符与尾段。
                        Layout.fillWidth: true
                        Layout.maximumWidth: implicitWidth
                        Layout.minimumWidth: Theme.toolbarSelectMinWidth
                        session: app
                    }

                    MetaLabel {
                        Layout.fillWidth: true
                        visible: !app.ytdlpReady
                        text: qsTr("未找到。到设置窗下载一份，或指定 yt-dlp.exe 的位置。")
                        color: Theme.severeFg
                        elide: Text.ElideMiddle
                    }

                    // 余量空位（2026-12-13 二轮定案）：芯片/齿轮钉右端靠它吃余量，
                    // 空白不归属任何控件的悬停区或弹层宽。
                    Item {
                        Layout.fillWidth: true
                    }

                    // 「待挑选 N 条」芯片（票 18，ui.md 屏幕骨架 11）：解析窗的重开入口，
                    // 摆在保存位置之后、微信芯片之前。窗口开着时不出现；
                    // 三档（待挑选 / 正在解析… / 解析失败）的状态源在 AppSession。
                    ResolveChip {
                        Layout.alignment: Qt.AlignVCenter
                        Layout.leftMargin: Theme.space3
                        visible: app.resolveChipVisible
                        stateLabel: app.resolveChipLabel
                        tone: app.resolveChipTone
                        onClicked: app.reopenResolveWindow()
                    }

                    // 微信代理的常驻芯片（ui.md 屏幕骨架 7）。系统代理会被别的程序改掉，
                    // 所以它一直可见；点进去开设置窗并落到「微信视频号」类（v0.2 票 02 起
                    // 分类本身就是定位，旧的滚动定位退役），起停在那儿做（要过提权确认）。
                    ProxyChip {
                        Layout.alignment: Qt.AlignVCenter
                        Layout.leftMargin: Theme.space3
                        stateLabel: app.proxyStateLabel
                        tone: app.proxyStateTone
                        onClicked: app.showSettingsCategory("wechat")
                    }
                }
            }
            IconButton {
                id: settingsButton
                anchors.right: parent.right
                anchors.rightMargin: Theme.space4 + Theme.hitAreaToolbar + Theme.space2
                anchors.verticalCenter: parent.verticalCenter
                width: Theme.hitAreaToolbar
                height: Theme.hitAreaToolbar
                glyph: Theme.iconSettings
                text: qsTr("设置")
                hint: text
                onClicked: app.showSettingsWindow()
            }
        }

        // 内联提示（v0.2 票 01 起住工具条下方）：用户能就地修复的走内联，不用 toast
        //（ui.md 状态与反馈）。解析失败时服务层给的是适配器翻译过的那一句；后端只是没解析出
        // 条目时是另一句；档位被可用性改掉时是 accent 那一句（票 06），所以颜色跟着 tone 走。
        // 行上的失败原因不在这里，在条目行第三行（下载失败要留在原地）。只在非空时出现。
        Text {
            Layout.leftMargin: Theme.space4
            Layout.topMargin: Theme.space2
            visible: !web.showing && !!web.notice
            text: qsTr("网页视频嗅探 · %1").arg(web.notice)
            color: Theme.accentFg
            font.pixelSize: Theme.fontSizeMeta
            font.contextFontMerging: true
            lineHeightMode: Text.FixedHeight
            lineHeight: Theme.lineHeightMeta
        }
        Text {
            id: noticeLabel

            Layout.fillWidth: true
            Layout.leftMargin: Theme.space4
            Layout.rightMargin: Theme.space4
            Layout.topMargin: Theme.space2
            text: app.notice
            visible: app.notice.length > 0
            color: app.noticeTone === "accent" ? Theme.accentFg : Theme.dangerFg
            font.pixelSize: Theme.fontSizeMeta
            font.weight: Theme.fontWeightRegular
            font.contextFontMerging: true
            lineHeightMode: Text.FixedHeight
            lineHeight: Theme.lineHeightMeta
            wrapMode: Text.Wrap
        }

        RowLayout {
            visible: app.spaceBlocked
            Layout.fillWidth: true
            Layout.leftMargin: Theme.space4
            Layout.rightMargin: Theme.space4
            Layout.topMargin: Theme.space2
            spacing: Theme.space3

            Text {
                Layout.fillWidth: true
                text: qsTr("临时区或媒体库空间不足，已停止派发新任务。请腾出空间后继续。")
                color: Theme.dangerFg
                font.pixelSize: Theme.fontSizeMeta
                lineHeightMode: Text.FixedHeight
                lineHeight: Theme.lineHeightMeta
                font.contextFontMerging: true
                wrapMode: Text.Wrap
            }
            Button {
                text: qsTr("重新检查并继续")
                onClicked: app.continueAfterSpace()
            }
        }

        QueueRecoveryBar {
            queueCount: app.entries.queueCount
            Layout.fillWidth: true
            Layout.leftMargin: Theme.space4
            Layout.rightMargin: Theme.space4
            Layout.topMargin: Theme.space2
            session: app
            onViewRequested: window.showQueue()
        }

        // ---- 分类 tabs 与搜索 ----
        //
        // tab 行的底与下沿边框由这个容器出（TabBar 自己不画底，见 src/ui/TabBar.qml）：
        // tab 与搜索框共用一条底，画在控件里就会画两遍、搜索框那一段还缺底。
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: Theme.controlHeight + Theme.space2
            color: Theme.canvasSubtle

            Rectangle {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                height: Theme.borderWidth
                color: Theme.borderDefault
            }

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: Theme.space1
                anchors.rightMargin: Theme.space4
                spacing: Theme.space2

                TabBar {
                    id: categories
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    clip: true
                    Layout.preferredHeight: Theme.controlHeight
                    // 贴底：选中项下沿那条指示条要压在容器的 1px 边框上。
                    Layout.alignment: Qt.AlignBottom
                    // 初值取自会话，之后由 tab 栏自己管。绑成 app.categoryIndex 的话，
                    // 用户第一次点击就会把绑定打断，留下一条看着还活其实已死的绑定。
                    Component.onCompleted: currentIndex = app.categoryIndex
                    onCurrentIndexChanged: app.setCategoryIndex(currentIndex)

                    Repeater {
                        model: app.categoryLabels

                        TabButton {
                            required property int index
                            required property string modelData

                            horizontalPadding: window.width < 820 ? Theme.space2 : Theme.space3
                            text: index === 1 && app.entries.queueCount
                                  ? modelData + "  " + app.entries.queueCount
                                  : modelData
                            Rectangle {
                                visible: index === 1 && app.entries.queueNeedsAttention
                                anchors.right: parent.right
                                anchors.top: parent.top
                                anchors.topMargin: Theme.space1
                                width: Theme.space2
                                height: width
                                radius: width / 2
                                color: Theme.dangerFg
                            }
                        }
                    }
                }

                // 计数与排序（v0.3 票 01，对齐 4KVD+ 的「N items」+ 排序钮）。
                // 计数 = 过滤后的可见行数，随分类/搜索联动；排序段内生效（模型层），
                // 会话内有效、不持久化。解析窗不加排序（批次序 = 后端序）。
                Text {
                    Layout.alignment: Qt.AlignVCenter
                    text: qsTr("%1 条").arg(window.inQueue ? app.entries.queueResultCount
                                          : window.inCollectionList ? listArea.collectionCount : entryList.count)
                    color: Theme.fgMuted
                    font.pixelSize: Theme.fontSizeMeta
                    font.weight: Theme.fontWeightRegular
                    font.contextFontMerging: true
                    font.features: Theme.fontFeaturesTabular
                    lineHeightMode: Text.FixedHeight
                    lineHeight: Theme.lineHeightMeta
                }

                IconButton {
                    id: sortButton
                    // 合集实体行列表按最近入库序，不提供排序；详情与其余 tab 照常（v0.6 票 06）。
                    visible: !window.inQueue && !window.inCollectionList

                    Layout.alignment: Qt.AlignVCenter
                    glyph: Theme.iconSort
                    text: qsTr("排序")
                    onClicked: sortMenu.open()

                    Menu {
                        id: sortMenu

                        x: 0
                        y: sortButton.height + Theme.space1

                        Repeater {
                            model: app.sortLabels

                            MenuItem {
                                required property int index
                                required property string modelData

                                text: modelData
                                checkable: true
                                checked: app.sortOrderIndex === index
                                onTriggered: app.setSortOrderIndex(index)
                            }
                        }
                    }
                }

                // 列表 / 封面网格切换（v0.6 票 07）：只服务于合集实体行这一级，
                // 照排序钮 + 菜单的现成模式；偏好共用一个、QSettings 持久化（AppSession）。
                // 详情保持列表形态，切换钮随实体行列表一起隐。
                IconButton {
                    id: viewButton

                    visible: window.inCollectionList

                    Layout.alignment: Qt.AlignVCenter
                    glyph: app.collectionGridView ? Theme.iconList : Theme.iconGrid
                    text: qsTr("视图")
                    hint: text
                    onClicked: viewMenu.open()

                    Menu {
                        id: viewMenu

                        x: 0
                        y: viewButton.height + Theme.space1

                        MenuItem {
                            text: qsTr("列表")
                            checkable: true
                            checked: !app.collectionGridView
                            onTriggered: app.setCollectionGridView(false)
                        }
                        MenuItem {
                            text: qsTr("封面网格")
                            checkable: true
                            checked: app.collectionGridView
                            onTriggered: app.setCollectionGridView(true)
                        }
                    }
                }

                TextField {
                    id: searchField

                    Layout.preferredWidth: window.width < 820 ? 136 : Theme.controlImplicitWidth + Theme.space5
                    Layout.alignment: Qt.AlignVCenter
                    placeholderText: window.inCollectionList ? qsTr("搜索合集") : qsTr("搜索标题或作者")
                    // 每敲一个字就过滤：票面要百条规模下即时响应，模型侧实测 500 条 0.04ms。
                    onTextChanged: app.setSearchText(text)
                }
            }
        }

        Button {
            Layout.leftMargin: Theme.space4
            property string failedUrl: app.notice.length && app.noticeTone === "danger"
                                       ? app.failedResolveUrl() : ""
            visible: !!failedUrl
            text: qsTr("尝试网页视频嗅探…")
            onClicked: window.showWeb(failedUrl)
        }

        // ---- 通栏列表 ----
        //
        // ui.md 屏幕骨架 4：主列表是「库 + 在飞下载」，下载中的条目就在库列表里。
        // 合集解析结果住解析窗（票 18，ADR-0011），主列表不再承载批次、没有任何可勾的行。
        // 「播放列表」「频道」tab 是两级视图栈（v0.6 票 06）：合集实体行列表 ↔ 详情，
        // 详情顶行一条返回导航（分类名 / 合集标题）。其余 tab 形态不动。
        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0

            RowLayout {
                id: collectionBackNav

                visible: window.inCollectionDetail
                Layout.fillWidth: true
                Layout.preferredHeight: visible ? Theme.controlHeight + Theme.space2 : 0
                Layout.leftMargin: Theme.space4
                Layout.rightMargin: Theme.space4
                Layout.topMargin: Theme.space2
                spacing: Theme.space3

                Button {
                    text: qsTr("返回")
                    onClicked: {
                        // 两级各自从头看：返回清空搜索词（词归会话，框经信号回写）。
                        app.exitCollection()
                        app.setSearchText("")
                    }
                }

                Text {
                    Layout.fillWidth: true
                    Layout.alignment: Qt.AlignVCenter
                    text: app.categoryLabels[app.categoryIndex] + " / " + app.collectionDetailTitle
                    color: Theme.fgMuted
                    font.pixelSize: Theme.fontSizeBody
                    font.weight: Theme.fontWeightRegular
                    font.contextFontMerging: true
                    lineHeightMode: Text.FixedHeight
                    lineHeight: Theme.lineHeightBody
                    elide: Text.ElideRight
                }
            }

            Item {
                id: listArea

                Layout.fillWidth: true
                Layout.fillHeight: true

                ListView {
                    id: entryList

                    anchors.fill: parent
                    clip: true
                    visible: !window.inQueue && !window.inCollectionList
                    model: (window.inQueue || window.inCollectionList) ? null : app.entries

                    delegate: MainEntryRow {
                        width: entryList.width
                        session: app
                        onRecoveryClicked: key => window.recoverVideo(key)
                        onPlayClicked: app.play(index)
                        onOpenFolderClicked: app.openContainingFolder(index)
                        onRemoveClicked: {
                            // 记库路径而不是行号：对话框开着的时候模型可能因为下载完成而重排，
                            // 行号会指错人，库路径不会。标题存一份同理，正文里的名字不该跟着变。
                            confirmRemove.targetPath = model.libraryPath
                            confirmRemove.targetTitle = model.title
                            confirmRemove.open()
                        }
                    }

                    T.ScrollBar.vertical: ScrollBar {}
                }

                // 合集实体行列表（v0.6 票 06）：封面 + 标题 + 库条目计数，点击进详情。
                // 列表 / 网格二选一（v0.6 票 07）：藏的那份模型置空，不白养一屏委托。
                ListView {
                    id: collectionList

                    anchors.fill: parent
                    clip: true
                    visible: window.inCollectionList && !app.collectionGridView
                    model: window.inCollectionList && !app.collectionGridView ? app.collections : null

                    delegate: CollectionRow {
                        width: collectionList.width
                        title: model.title
                        count: model.count
                        coverSource: model.coverSource
                        onOpened: app.enterCollection(index)
                    }

                    T.ScrollBar.vertical: ScrollBar {}
                }

                // 合集封面网格（v0.6 票 07）：与实体行列表共用同一聚合模型，不重复计算；
                // 卡片点击进详情，与列表行同一导航。单元格 = 卡片 + 间隙（Theme 契约）。
                GridView {
                    id: collectionGrid

                    anchors.fill: parent
                    clip: true
                    visible: window.inCollectionList && app.collectionGridView
                    model: window.inCollectionList && app.collectionGridView ? app.collections : null
                    cellWidth: Theme.collectionCardWidth + Theme.collectionGridGap
                    cellHeight: Theme.collectionCardHeight + Theme.collectionGridGap
                    leftMargin: Theme.space4
                    rightMargin: Theme.space4
                    topMargin: Theme.space2

                    delegate: CollectionCard {
                        width: Theme.collectionCardWidth
                        title: model.title
                        count: model.count
                        coverSource: model.coverSource
                        onOpened: app.enterCollection(index)
                    }

                    T.ScrollBar.vertical: ScrollBar {}
                }

                // 空态（EmptyState 归票 03）。三种：搜索没匹配上、这个分类下没有、库里什么都没有。
                // 解析中与解析结果都不影响这里（票 18）：骨架与批次住解析窗，主列表全程自由。
                // 三种文案收进两张表、状态收成一个下标：title 与 hint 各写一遍三岔判断的话，
                // 加一种空态就要改两处。
                //
                // 表与下标声明在这个 Item 上、用 id 取：QML 的裸名字查找只走「本对象 → 文件根」，
                // 不走对象父子链，写在 EmptyState 里直接读会 ReferenceError、空态整块不画
                //（票 03 落地时就是这个样子，票 05 加回两个常空的 tab 时才在真窗口暴露）。
                // 合集行数：列表 / 网格共用同一模型，取当前上屏那份的计数（v0.6 票 07）。
                readonly property int collectionCount: app.collectionGridView ? collectionGrid.count
                                                                              : collectionList.count
                readonly property int emptyKind: app.searchText.trim().length > 0 ? 1
                                                 : app.categoryIndex > 0 ? 2 : 0
                readonly property var emptyTitles: [qsTr("库里还没有条目"),
                                                    qsTr("没有匹配的条目"),
                                                    qsTr("这个分类下还没有条目")]
                readonly property var emptyHints: [qsTr("粘贴一条链接开始下载。"),
                                                   qsTr("换个词，或清空搜索框看全部。"),
                                                   qsTr("换个分类看看，或粘贴一条链接下载。")]

                EmptyState {
                    anchors.fill: parent
                    visible: !window.inQueue
                             && (window.inCollectionList ? listArea.collectionCount : entryList.count) === 0
                    // categoryIndex 0 是「全部」：只有它还空着才是真的空库。
                    title: listArea.emptyTitles[listArea.emptyKind]
                    hint: listArea.emptyHints[listArea.emptyKind]
                }

                Loader {
                    anchors.fill: parent
                    active: window.inQueue
                    sourceComponent: DownloadQueue {
                        session: app
                        shortcutsEnabled: !searchField.activeFocus && !web.showing && !discardDialog.visible && !playlistDialog.visible && !exitDialog.visible
                        onRecoveryRequested: key => window.recoverVideo(key)
                    }
                }
            }
        }
    }

    // 首次运行的下载确认（票 07）。从上游官方发行页拉可执行文件并运行它，
    // 属于 ui.md「需要确认的走对话框」那一档：静默下 60MB 会让人以为软件在偷偷干什么。
    // 拒绝一次就记住，之后缺失的后端在状态卡上各自给一颗「下载」按钮。
    Dialog {
        id: provisioningOffer

        anchors.centerIn: parent
        title: qsTr("下载后端可执行文件？")
        closePolicy: T.Popup.NoAutoClose

        contentItem: ColumnLayout {
            spacing: Theme.space3

            Text {
                Layout.fillWidth: true
                text: app.provisioningOfferText
                color: Theme.fgMuted
                font.pixelSize: Theme.fontSizeBody
                font.weight: Theme.fontWeightRegular
                font.contextFontMerging: true
                lineHeightMode: Text.FixedHeight
                lineHeight: Theme.lineHeightBody
                wrapMode: Text.Wrap
            }

            Text {
                Layout.fillWidth: true
                text: app.backendRoot
                color: Theme.fgMuted
                font.family: Theme.fontFamilyMono
                font.pixelSize: Theme.fontSizeMeta
                font.contextFontMerging: true
                wrapMode: Text.WrapAnywhere
            }

            RowLayout {
                Layout.alignment: Qt.AlignRight
                spacing: Theme.space2

                Button {
                    text: qsTr("以后再说")
                    onClicked: {
                        app.declineProvisioningOffer()
                        provisioningOffer.close()
                    }
                }

                Button {
                    role: Button.Primary
                    text: qsTr("下载")
                    onClicked: {
                        app.acceptProvisioningOffer()
                        provisioningOffer.close()
                    }
                }
            }
        }

        // AppSession 在构造时就决定了要不要问，所以窗口一建好就该弹。
        Component.onCompleted: {
            if (app.provisioningOfferVisible)
                open()
        }
    }

    WebDrawer {
        id: web
        anchors.fill: parent
        fullScreen: !!item?.videoFullScreen
        notice: item?.acquisition.hint ?? ""
        onOpenRequested: window.showWeb()
        panel: WebVideoPane {
            session: app
            exitPromptVisible: exitDialog.visible
            onFoldRequested: web.fold()
            onFinished: web.endSession()
        }
    }

    // 删除确认（ui.md 反馈三级：需要确认的走对话框）。声明在窗口根上，
    // 所以 anchors.centerIn: parent 就是居中在窗口内容区。
    Dialog {
        id: confirmRemove

        property string targetPath
        property string targetTitle

        anchors.centerIn: parent
        title: qsTr("删除这个条目？")

        contentItem: ColumnLayout {
            spacing: Theme.space3

            Text {
                Layout.fillWidth: true
                text: qsTr("「%1」的媒体文件与元数据会一起从库目录删掉，不进回收站。")
                          .arg(confirmRemove.targetTitle)
                color: Theme.fgMuted
                font.pixelSize: Theme.fontSizeBody
                font.weight: Theme.fontWeightRegular
                font.contextFontMerging: true
                lineHeightMode: Text.FixedHeight
                lineHeight: Theme.lineHeightBody
                wrapMode: Text.Wrap
            }

            RowLayout {
                Layout.alignment: Qt.AlignRight
                spacing: Theme.space2

                Button {
                    text: qsTr("取消")
                    onClicked: confirmRemove.close()
                }

                Button {
                    role: Button.Danger
                    text: qsTr("删除")
                    onClicked: {
                        app.removeEntry(confirmRemove.targetPath)
                        confirmRemove.close()
                    }
                }
            }
        }
    }
}

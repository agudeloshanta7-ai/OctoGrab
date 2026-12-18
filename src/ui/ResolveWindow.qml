import QtQuick
import QtQuick.Layouts
import QtQuick.Window
import QtQuick.Templates as T

// 解析窗（ui.md 组件归属表，票 18 建，ADR-0011）：合集类链接解析结果的唯一住所。
//
// 非模态、原生标题栏、不置顶、任务栏独立一条；关即藏（批次留内存，工具条芯片重开）；
// 单窗口按来源追加（ADR-0017）。入队的行离开窗口、移回主列表走既有进度 / 失败 / 重试，
// 行全被下载领走时自动藏（显隐状态机在 AppSession，这里只画与转发）。
//
// session 用 var 而不是 AppSession：OctoGrab.UI 不 import 应用模块（方向反了会成环），
// 绑定走动态查找。与 SettingsWindow 的 property AppSession session 是同一个分工的两种写法。
Window {
    id: resolveWindow

    property var session
    readonly property bool grouped: session ? session.groupedPreview : false
    readonly property bool usePreset: grouped && session.smartMode
    // 主窗口：打开时居中于它。位置不跨次记忆——每次从藏到显都重新居中。
    property var hostWindow
    signal webRequested()
    property string pasteFailure: ""

    function appendLinks() {
        pasteFailure = session.pasteAndResolve() ? "" : session.notice
    }

    width: 900
    height: 640
    minimumWidth: 640
    minimumHeight: 480
    title: session ? session.resolveWindowTitle : ""
    color: Theme.canvasDefault
    visible: !!session && session.resolveWindowVisible && (!hostWindow || hostWindow.visible)

    // 关即藏：关闭只是藏起窗口，批次留在内存里（ADR-0011 否决了「关即丢」——
    // 重新解析不是免费的，误关的代价不该挂在一次手滑上）。
    // 这里不能写 close.accepted = false：退出时 QGuiApplication 会先 closeAllWindows()，
    // 被拒的关闭会取消 quit——窗口全没了、事件循环还在空转（实测 CPU 0 僵尸进程）。
    // 接受关闭同样是藏：QML 窗对象不销毁，visible 绑定也不破（芯片重开实测可用）。
    onClosing: function (close) {
        if (session)
            session.hideResolveWindow()
    }

    onVisibleChanged: {
        if (!visible)
            pasteFailure = ""
        if (visible && hostWindow) {
            x = hostWindow.x + (hostWindow.width - width) / 2
            y = hostWindow.y + (hostWindow.height - height) / 2
        }
    }

    // 置前与显隐分开：显隐由 resolveWindowVisible 驱动，置前是单独一个动作——
    // 主窗口在托盘时只留结果与芯片，恢复主窗口后仍能打开原批次。
    Connections {
        target: session

        function onResolveWindowRaiseRequested() {
            if (hostWindow && !hostWindow.visible) {
                session.hideResolveWindow()
                return
            }
            resolveWindow.raise()
            resolveWindow.requestActivate()
        }

        // 清空时会话清词，框跟着清（绑定会被用户输入破掉，所以走信号回写）。
        function onBatchSearchTextChanged() {
            batchSearchField.text = session.batchSearchText
        }
    }

    Shortcut {
        sequence: "Ctrl+V"
        enabled: !batchSearchField.activeFocus
        onActivated: resolveWindow.appendLinks()
    }

    // 与主窗口同一条加速键：Ctrl+F 聚焦搜索，再按一次全选方便换新词。
    // 默认 WindowShortcut 作用域：只在本窗激活时响应，不与主窗口那份打架。
    Shortcut {
        sequence: "Ctrl+F"
        onActivated: {
            batchSearchField.forceActiveFocus()
            batchSearchField.selectAll()
        }
    }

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
        anchors.fill: parent
        spacing: 0

        // ---- 工具条：类型 / 档位 / 格式 / 保存位置 ----
        //
        // 三颗下拉与主工具条绑同一份全局状态（一份状态、两个视图，任一侧改另一侧跟着变）——
        // 批量不是另一套参数。保存位置可点换目录（票 19），格式两维子菜单（票 22），均与主工具条镜像。
        Rectangle {
            id: resolveToolbar

            Layout.fillWidth: true
            Layout.preferredHeight: Theme.controlHeight + Theme.space3 * 2
            color: Theme.canvasSubtle

            // 三颗下拉统一宽与主工具条镜像（2026-12-13 定案）：同一算法同一份候选集合，
            // 两窗列位同源；字幕下拉不在三颗之列，照旧自然宽。
            readonly property real selectWidth: Theme.toolbarSelectWidth(
                [session.mediaTypeLabels, session.qualityTierLabels,
                 session.formatContainerLabels, session.formatAudioLabels])

            Rectangle {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                height: Theme.borderWidth
                color: Theme.borderDefault
            }

            Flickable {
                id: toolbarStrip
                anchors.fill: parent
                anchors.leftMargin: Theme.space4
                anchors.rightMargin: Theme.space4
                contentWidth: toolbarItems.width
                contentHeight: height
                boundsBehavior: Flickable.StopAtBounds
                clip: true
                T.ScrollBar.horizontal: ScrollBar {}
            }

            RowLayout {
                id: toolbarItems
                parent: toolbarStrip.contentItem
                width: Math.max(toolbarStrip.width, Layout.minimumWidth)
                height: toolbarStrip.height
                spacing: Theme.space2

                MetaLabel {
                    text: qsTr("类型")
                }

                TierSelect {
                    labels: session.mediaTypeLabels
                    reasons: session.mediaTypeReasons
                    selected: session.mediaTypeIndex
                    uniformWidth: resolveToolbar.selectWidth
                    onChosen: function (index) { session.setMediaType(index) }
                }

                MetaLabel {
                    text: qsTr("档位")
                    Layout.leftMargin: Theme.space3
                }

                TierSelect {
                    labels: session.qualityTierLabels
                    reasons: session.qualityReasons
                    // 附注与撑开弹层（v0.3 票 04）：增强只住解析窗，主窗工具条不写这两行；
                    // 撑开只在增强态开——批量/音频/灰档的弹层契约一字不动。
                    details: session.qualityTierDetails
                    fitPopupToContent: session.qualityTierDetailsEnhanced
                    selected: session.qualityTierIndex
                    uniformWidth: resolveToolbar.selectWidth
                    onChosen: function (index) { session.setQualityTier(index) }
                }

                // 格式下拉（票 22）：与主工具条镜像，同一份全局状态。
                MetaLabel {
                    text: qsTr("格式")
                    Layout.leftMargin: Theme.space3
                }

                FormatSelect {
                    containerLabels: session.formatContainerLabels
                    codecLabels: session.formatCodecLabels
                    containerIndex: session.formatContainerIndex
                    codecIndex: session.formatCodecIndex
                    audioMode: session.formatAudioMode
                    audioLabels: session.formatAudioLabels
                    audioIndex: session.formatAudioIndex
                    summary: session.formatSummary
                    disabledReason: session.formatEnabled ? "" : session.formatReason
                    uniformWidth: resolveToolbar.selectWidth
                    onContainerChosen: function (index) { session.setFormatContainer(index) }
                    onCodecChosen: function (index) { session.setFormatCodec(index) }
                    onAudioChosen: function (index) { session.setFormatAudio(index) }
                }

                // 字幕下拉（v0.3 票 05）：候选 = 待挑条目人工字幕的并集，整批无字幕
                // 时标签与盒子整体缺席（不装样子）。勾选是会话态，新批零勾选。
                MetaLabel {
                    text: qsTr("字幕")
                    Layout.leftMargin: Theme.space3
                    visible: session.subtitleSelectVisible && !resolveWindow.usePreset
                }

                SubtitleSelect {
                    visible: session.subtitleSelectVisible && !resolveWindow.usePreset
                    labels: session.subtitleMenuLabels
                    checkedLanguages: session.subtitleLanguages.map(
                        function (language) {
                            return session.subtitleSelection.indexOf(language) >= 0
                        })
                    summary: session.subtitleSummary
                    onLanguageToggled: function (index, checked) {
                        session.setSubtitleLanguageChecked(index, checked)
                    }
                }

                MetaLabel {
                    text: qsTr("保存位置")
                    Layout.leftMargin: Theme.space3
                }

                SaveLocationPath {
                    // 宽随路径内容动态（2026-12-13 二轮定案，与主工具条镜像）：
                    // fillWidth 封顶 implicitWidth，余量不吃、紧张先让位到 120。
                    Layout.fillWidth: true
                    Layout.maximumWidth: implicitWidth
                    Layout.minimumWidth: Theme.toolbarSelectMinWidth
                    session: resolveWindow.session
                }
            }
        }

        // ---- 搜索：过滤本批（标题 / 作者），不带 tabs ----
        //
        // tabs 是库的分类，一批条目来自同一个合集，分类没有意义（ADR-0011）。
        // 勾选跨过滤保留，全选 / 反选管当前可见的可勾行——票 14/15 的作用域规则原样继承。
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
                anchors.leftMargin: Theme.space4
                anchors.rightMargin: Theme.space4
                spacing: Theme.space2

                Button {
                    objectName: "appendLinks"
                    text: qsTr("粘贴链接")
                    onClicked: resolveWindow.appendLinks()
                }

                Button {
                    objectName: "clearPreview"
                    role: Button.Ghost
                    text: qsTr("清空")
                    onClicked: session.clearPreview()
                }

                MetaLabel {
                    visible: resolveWindow.grouped
                    Layout.fillWidth: true
                    elide: Text.ElideRight
                    text: session.resolving ? qsTr("正在解析…")
                          : resolveWindow.usePreset ? qsTr("智能模式 · 按工具条和字幕预设下载")
                          : qsTr("按来源选择，确认后入队")
                }

                Item {
                    visible: !resolveWindow.grouped
                    Layout.fillWidth: true
                }

                TextField {
                    id: batchSearchField
                    objectName: "batchSearch"

                    Layout.preferredWidth: Theme.controlImplicitWidth + Theme.space5
                    Layout.alignment: Qt.AlignVCenter
                    placeholderText: qsTr("搜索标题或作者")
                    // 词归会话持有，但 text 不能绑 session.batchSearchText：用户一输入绑定就破，
                    // 清空时会话清词只清得到过滤器、清不到框里那个旧词。
                    // 改由会话信号回写（下面 Connections），输入经 onTextChanged 上交。
                    onTextChanged: session.setBatchSearchText(text)
                }
            }
        }

        MetaLabel {
            objectName: "pasteFailure"
            Layout.fillWidth: true
            Layout.leftMargin: Theme.space4
            Layout.rightMargin: Theme.space4
            Layout.topMargin: Theme.space2
            text: resolveWindow.pasteFailure
            visible: text.length > 0 && text === session.notice
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            color: Theme.dangerFg
            font.pixelSize: Theme.fontSizeMeta
            lineHeight: Theme.lineHeightMeta
        }

        MetaLabel {
            objectName: "spacePreview"
            readonly property var estimate: session.spacePreview
            Layout.fillWidth: true
            Layout.leftMargin: Theme.space4
            Layout.rightMargin: Theme.space4
            Layout.topMargin: Theme.space2
            visible: text.length > 0
            text: estimate.insufficient ? qsTr("预计空间不足，可调整选择。%1").arg(estimate.text)
                                        : estimate.text
            color: estimate.insufficient ? Theme.dangerFg : Theme.fgMuted
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            font.pixelSize: Theme.fontSizeMeta
            lineHeight: Theme.lineHeightMeta
        }

        // ---- 批量操作条（票 05 建，票 18 移进解析窗）----
        SelectionBar {
            Layout.fillWidth: true
            Layout.preferredHeight: implicitHeight
            visible: session.selectionBarVisible
            allSelected: session.allVisibleSelected
            someSelected: session.someVisibleSelected
            selectedCount: session.selectedCount
            grouped: resolveWindow.grouped
            directCount: session.selectedDirectCount
            batchCount: session.selectableRowCount
            onSelectAllToggled: function (selected) {
                session.setAllSelected(selected)
            }
            onInvertClicked: session.invertSelection()
            onDownloadClicked: session.downloadSelected()
        }

        // ---- 批次列表 / 骨架 / 失败 / 零条 ----
        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true

            ListView {
                id: batchList

                anchors.fill: parent
                clip: true
                model: session.batchEntries
                visible: resolveWindow.grouped || !session.resolving

                delegate: Loader {
                    id: batchRow
                    required property var model
                    required property int index
                    width: batchList.width
                    sourceComponent: model.groupHeader ? groupHeading : episode

                    Component {
                        id: groupHeading
                        Rectangle {
                            implicitHeight: Math.max(Theme.controlHeight, statusText.implicitHeight)
                                            + Theme.space3
                            color: Theme.canvasSubtle
                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: Theme.space4
                                anchors.rightMargin: Theme.space4
                                spacing: Theme.space2
                                CheckBox {
                                    checkable: false
                                    enabled: batchRow.model.groupCheckState >= 0
                                    checkState: enabled ? batchRow.model.groupCheckState : Qt.Unchecked
                                    Accessible.name: qsTr("选择整组")
                                    onClicked: session.setGroupSelected(batchRow.index, checkState !== Qt.Checked)
                                }
                                IconButton {
                                    glyph: batchRow.model.groupExpanded ? Theme.iconChevronDown : Theme.iconChevronRight
                                    text: batchRow.model.groupExpanded ? qsTr("折叠来源") : qsTr("展开来源")
                                    onClicked: session.toggleGroup(batchRow.index)
                                }
                                MetaLabel {
                                    Layout.fillWidth: true
                                    text: qsTr("来源 %1").arg(batchRow.model.title)
                                    textFormat: Text.PlainText
                                    color: Theme.fgDefault
                                    font.pixelSize: Theme.fontSizeSection
                                    font.weight: Theme.fontWeightSemibold
                                    lineHeight: Theme.lineHeightSection
                                    elide: Text.ElideMiddle
                                }
                                MetaLabel {
                                    id: statusText
                                    Layout.preferredWidth: Math.min(implicitWidth, batchList.width * 0.48)
                                    text: batchRow.model.previewStatus
                                    textFormat: Text.PlainText
                                    wrapMode: Text.Wrap
                                    color: batchRow.model.failureReason ? Theme.dangerFg : Theme.fgMuted
                                }
                                Button {
                                    visible: !!batchRow.model.failureReason
                                    objectName: visible ? "retrySource" : ""
                                    role: Button.Ghost
                                    text: qsTr("重试")
                                    onClicked: session.retrySource(batchRow.model.sourceGroup)
                                }
                            }
                        }
                    }
                    Component {
                        id: episode
                        EntryRow {
                            title: batchRow.model.title
                            author: batchRow.model.author
                            durationText: batchRow.model.durationText
                            sizeText: batchRow.model.sizeText
                            resolutionText: batchRow.model.resolutionText
                            fpsText: batchRow.model.fpsText
                            thumbnailSource: batchRow.model.thumbnailUrl
                            downloadState: batchRow.model.downloadState
                            progress: batchRow.model.downloadProgress
                            speedText: batchRow.model.speedText
                            backendName: batchRow.model.backendName
                            watermarkFree: batchRow.model.watermarkFree
                            backendChoices: resolveWindow.usePreset ? [] : batchRow.model.backendChoices
                            backendChoiceIndex: batchRow.model.backendChoiceIndex
                            failureReason: batchRow.model.failureReason
                            selectable: batchRow.model.selectable
                            selected: batchRow.model.selected
                            previewOnly: resolveWindow.grouped
                            previewStatus: batchRow.model.previewStatus
                            onDownloadClicked: session.downloadBatchRow(batchRow.index)
                            onSelectionToggled: checked => session.toggleSelected(batchRow.index, checked)
                            onBackendChoiceSelected: choice => session.setBatchBackendChoice(batchRow.index, choice)
                        }
                    }
                }

                T.ScrollBar.vertical: ScrollBar {}
            }

            // 解析失败变体：原因住窗口里，窗口留着等用户手动关（不自动藏——没有行可走）。
            // 芯片的 danger 档是它被藏起后的重开入口。
            EmptyState {
                anchors.fill: parent
                visible: !session.resolving && session.resolveFailureReason.length > 0
                title: qsTr("解析失败")
                hint: session.resolveFailureReason
            }

            RowLayout {
                anchors.horizontalCenter: parent.horizontalCenter
                anchors.bottom: parent.bottom
                anchors.bottomMargin: Theme.space4
                visible: !session.resolving && session.resolveFailureReason.length > 0
                spacing: Theme.space2
                Button {
                    text: qsTr("重试")
                    onClicked: session.retrySource(0)
                }
                Button {
                    text: qsTr("尝试网页视频嗅探…")
                    onClicked: resolveWindow.webRequested()
                }
            }

            // 零条：原主列表 notice 的「没解析出条目…」移来这里（票 18）。
            // 解析出了条目但都已在库时换一句：那时说「没解析出条目」是谎话。
            EmptyState {
                anchors.fill: parent
                visible: !resolveWindow.grouped && !session.resolving && session.resolveFailureReason.length === 0
                         && batchList.count === 0
                title: session.resolveAllProcessed ? qsTr("没有新条目") : qsTr("没解析出条目")
                hint: session.resolveAllProcessed
                      ? qsTr("解析出的内容都已在库里。到主列表「已处理」分类看看。")
                      : qsTr("检查链接是否指向一条公开的内容。")
            }

            // 解析中：3–5 行骨架 + 一行「正在解析…」（ui.md 加载态两种之一）。
            // 骨架住窗口，主列表全程不受解析影响（票 18）。灰块用 neutral.muted，
            // 宽度取比例而不是像素：窗口多宽都是同一个形态。
            Column {
                id: skeleton

                anchors.fill: parent
                visible: session.resolving && !resolveWindow.grouped
                spacing: 0

                // 与 EntryRow 同一个左边界：勾选框的占位 + 缩略图，两块灰块共用这两个起点。
                readonly property int thumbLeft: Theme.space4 + Theme.hitAreaIcon + Theme.space2
                readonly property int textLeft: thumbLeft + Theme.thumbnailWidth + Theme.space3

                Item {
                    width: skeleton.width
                    height: Theme.entryRowHeight

                    MetaLabel {
                        anchors.left: parent.left
                        anchors.leftMargin: Theme.space4
                        anchors.verticalCenter: parent.verticalCenter
                        text: qsTr("正在解析…")
                    }
                }

                Repeater {
                    model: 4

                    delegate: Item {
                        width: skeleton.width
                        height: Theme.entryRowHeight

                        Rectangle {
                            anchors.left: parent.left
                            anchors.leftMargin: skeleton.thumbLeft
                            anchors.verticalCenter: parent.verticalCenter
                            width: Theme.thumbnailWidth
                            height: Theme.thumbnailHeight
                            radius: Theme.radiusSm
                            color: Theme.neutralMuted
                        }

                        Rectangle {
                            anchors.left: parent.left
                            anchors.leftMargin: skeleton.textLeft
                            anchors.bottom: parent.verticalCenter
                            anchors.bottomMargin: Theme.space1
                            width: parent.width * 0.35
                            height: Theme.lineHeightBody
                            radius: Theme.radiusSm
                            color: Theme.neutralMuted
                        }

                        Rectangle {
                            anchors.left: parent.left
                            anchors.leftMargin: skeleton.textLeft
                            anchors.top: parent.verticalCenter
                            anchors.topMargin: Theme.space1
                            width: parent.width * 0.2
                            height: Theme.lineHeightMeta
                            radius: Theme.radiusSm
                            color: Theme.neutralMuted
                        }
                    }
                }
            }
        }
    }
}

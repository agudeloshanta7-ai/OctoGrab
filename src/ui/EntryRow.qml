import QtQuick

// 条目行（ui.md「条目行的密度」：单档，行高 64、缩略图 96×54）。
// 领域数据一律以属性传进来，组件不认识模型也不认识后端：票 03 从库条目喂、票 05 从批量结果喂，
// 用的都是同一组属性。
Item {
    id: row

    property string title
    property string author
    property string durationText
    property string sizeText
    property string resolutionText
    property string fpsText
    property url thumbnailSource
    // 八个取值来自 EntryListModel 的 downloadState 角色：
    // pending / queued / downloading / paused / waitingConvert / converting / library / failed。
    property string downloadState: "pending"
    // <0 表示没有可显示的进度，缩略图下沿那条 overlay 就不画。
    property real progress: -1
    property string speedText
    property bool queueMode: false
    property real trailingSpace: 0
    property real actionColumnWidth: 0
    property bool inlineMetrics: false
    property real detailsHeight: 0
    readonly property real summaryHeight: Theme.entryRowHeight + (queueMode ? Theme.space3 : 0)
    property string platform
    property string formatText
    property string remainingText
    property int retrySeconds: 0
    readonly property bool retrying: queued && retrySeconds > 0
    signal retryClicked()
    property bool loginRequired: false
    signal loginClicked()
    readonly property string queueStatus: {
        if (retrying)
            return qsTr("%1 秒后重试").arg(retrySeconds)
        const state = queued ? qsTr("等待中") : paused ? qsTr("已暂停")
                    : waitingConvert ? qsTr("等待转换") : converting ? qsTr("转换中")
                    : failed ? qsTr("失败") : qsTr("下载中")
        return progress < 0 ? state : state + "  " + Math.round(progress * 100) + "%"
    }
    property string backendName
    property bool watermarkFree: false
    // 覆盖（ui.md 屏幕骨架 2）：还没入库时出处那一格能点，就地展开下拉换后端。
    // choices 少于两个就没有可选的，那一格退回票 02 的静态芯片。
    property var backendChoices: []
    property int backendChoiceIndex: 0
    readonly property bool showQueueChoice: queueMode && failed && backendChoices.length > 1
    // 回退穷尽之后的失败原因。适配器翻译好的两句话，行上原样显示（ui.md 反馈三级：内联）。
    property string failureReason
    property bool missingSource: false
    property bool confirmDirect: false
    property bool submissionUncertain: false
    // 批量勾选（票 05）。selectable 为假的行不画方块、只留白占位：库条目是既成事实，
    // 排队与下载中的行已经在这一次批量里了（理由见 EntryListModel::isSelectable）。
    property bool selectable: false
    property bool selected: false
    property bool previewOnly: false
    property string previewStatus: ""
    // 这一行显示的后端支不支持暂停/恢复/取消（v0.3 票 09）：不支持时下载中态的
    // 暂停/取消两钮灰掉 + 原因 tooltip（interactive 机制，票 22 先例），不装作全能。
    property bool pauseSupported: false

    // 测试与样张入口（照 FormatSelect.hintTooltip 先例）：灰掉原因 tooltip 挂在钮上。
    readonly property alias pauseButton: pauseAction
    readonly property alias cancelButton: cancelAction

    property bool restartOnResume: false
    property string recoveryKey
    property bool playlist: false
    readonly property alias recoveryButton: recover
    signal recoveryClicked(string key)
    signal downloadClicked()
    signal playClicked()
    signal openFolderClicked()
    signal removeClicked()
    // 行内暂停/恢复/取消（v0.3 票 09）。恢复走与下载/重试同一颗主按钮（位置不变），
    // 以单独的信号递出——它调的是 resumeDownload 而不是 download。
    signal pauseClicked()
    signal resumeClicked()
    signal cancelClicked()
    // 票 04：用户在出处那一格换选了后端。递下标而不是后端名——名字是显示用的，认后端靠 id。
    signal backendChoiceSelected(int choice)
    signal selectionToggled(bool selected)
    signal queueSelectionToggled(bool selected, bool extend)

    readonly property bool queued: downloadState === "queued"
    readonly property bool downloading: downloadState === "downloading"
    // 已暂停（v0.3 票 09）：进度冻结当前百分比、速度文字换「已暂停」、主按钮换「恢复」。
    readonly property bool paused: downloadState === "paused"
    // 转换两态（票 22）：下载收尾、产物在转换队列里排队 / 正在转换。
    readonly property bool waitingConvert: downloadState === "waitingConvert"
    readonly property bool converting: downloadState === "converting"
    readonly property bool inLibrary: downloadState === "library"
    readonly property bool failed: downloadState === "failed"
    // 已经在路上（排队 / 下载中 / 转换两态）：行尾那一格说的是进度，不再是一颗能点的下载按钮。
    readonly property bool onItsWay: queued || downloading || waitingConvert || converting
    readonly property bool hovered: hoverHandler.hovered

    // 元数据的数值列。固定列宽、列内右对齐，两个数值列才会在行与行之间对齐。
    component MetricColumn: Text {
        visible: !row.queueMode && !row.inlineMetrics
        width: Theme.metadataColumnWidth
        horizontalAlignment: Text.AlignRight
        anchors.verticalCenter: parent.verticalCenter
        color: Theme.fgMuted
        font.pixelSize: Theme.fontSizeMeta
        font.weight: Theme.fontWeightRegular
        font.contextFontMerging: true
        font.features: Theme.fontFeaturesTabular
        lineHeightMode: Text.FixedHeight
        lineHeight: Theme.lineHeightMeta
        elide: Text.ElideRight
    }

    implicitHeight: summaryHeight + detailsHeight
    Item {
        id: summary
        height: row.summaryHeight
    }

    // 失败行的底走 danger.muted——ui.md 状态色表里给这个 token 定的用处就是它。
    // 声明在悬停层之前，所以悬停仍然盖得住它。
    Rectangle {
        anchors.fill: parent
        color: Theme.dangerMuted
        visible: row.failed
    }

    Rectangle {
        anchors.fill: parent
        visible: row.queueMode && row.selected
        color: Theme.accentMuted
    }

    // 悬停底色。ui.md 专门为条目行立了 row.hover，不借按钮的 invisible-bg。
    Rectangle {
        anchors.fill: parent
        color: Theme.rowHover
        opacity: row.hovered ? 1 : 0

        Behavior on opacity {
            NumberAnimation { duration: Theme.durationFast; easing.bezierCurve: Theme.easingBezier }
        }
    }

    // 行分隔线用 border.muted：比控件边框浅一档，通栏列表里才不至于画成一张表格。
    Rectangle {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: Theme.borderWidth
        color: Theme.borderMuted
    }

    HoverHandler {
        id: hoverHandler
    }

    // 勾选框在最左，命中区 24、方块 16，占位常驻（ui.md 条目行的密度）。
    // 不可勾的行整块不出现，但占位还在：行的左边界不会随行的状态左右跳。
    CheckBox {
        id: selectionBox
        objectName: "selectTask"

        anchors.left: parent.left
        anchors.leftMargin: Theme.space2
        anchors.verticalCenter: summary.verticalCenter
        visible: row.selectable
        checked: row.selected
        // 未勾选时只留白占位，悬停或键盘聚焦才把方块放出来。
        indicatorRevealed: row.queueMode || checked || hovered || activeFocus
        onClicked: row.queueMode ? row.queueSelectionToggled(checked, false) : row.selectionToggled(checked)
        Keys.onSpacePressed: event => {
            event.accepted = row.queueMode && !!(event.modifiers & Qt.ShiftModifier)
            if (event.accepted && !event.isAutoRepeat)
                row.queueSelectionToggled(!row.selected, true)
        }
        MouseArea {
            anchors.fill: parent
            enabled: row.queueMode
            onClicked: mouse => {
                selectionBox.forceActiveFocus()
                row.queueSelectionToggled(!row.selected, !!(mouse.modifiers & Qt.ShiftModifier))
            }
        }
    }

    Thumbnail {
        id: thumbnail

        // 勾选框的占位是固定的一段（命中区 24 + 左间距 8），不可勾的行也留着：
        // 两种行的缩略图与文字列起点必须一致，否则「已处理」与「待下载」混在一起时左右晃。
        anchors.left: parent.left
        anchors.leftMargin: Theme.space4 + Theme.hitAreaIcon + Theme.space2
        anchors.verticalCenter: summary.verticalCenter
        source: row.thumbnailSource
        durationText: row.durationText
        // 已暂停也画冻结的进度（v0.3 票 09 定案 4）：进度条停在暂停那一刻的百分比。
        progress: !row.queueMode && (row.downloading || row.converting || row.paused) ? row.progress : -1
        playOverlayVisible: row.inLibrary
        onPlayOverlayClicked: row.playClicked()
    }

    // 右侧动作区。ui.md：下载中时这一格临时换成速度文字，不同时出现两套动作。
    Row {
        id: actionArea
        width: row.queueMode ? Math.max(implicitWidth, row.width < 720 ? 96 : 128) : implicitWidth
        layoutDirection: row.queueMode ? Qt.RightToLeft : Qt.LeftToRight

        anchors.right: parent.right
        anchors.rightMargin: Theme.space4 + row.trailingSpace
        anchors.verticalCenter: summary.verticalCenter
        height: Theme.controlHeight
        spacing: Theme.space2

        // 库条目的三个动作。不做「悬停才显形」：契约要求键盘聚焦到该行时动作必须常驻显形，
        // 常驻是这条要求唯一不会失手的实现，而三枚 24px 图标也占不了多少横向空间。
        IconButton {
            glyph: Theme.iconPlay
            text: qsTr("播放")
            visible: row.inLibrary
            anchors.verticalCenter: parent.verticalCenter
            onClicked: row.playClicked()
        }

        IconButton {
            glyph: Theme.iconFolder
            text: qsTr("打开所在位置")
            visible: row.inLibrary
            anchors.verticalCenter: parent.verticalCenter
            onClicked: row.openFolderClicked()
        }

        IconButton {
            glyph: Theme.iconDelete
            text: qsTr("删除")
            danger: true
            visible: row.inLibrary
            anchors.verticalCenter: parent.verticalCenter
            onClicked: row.removeClicked()
        }

        Text {
            id: speedLabel
            objectName: row.retrying && !row.queueMode ? "retryStatus" : ""

            height: Theme.controlHeight
            // 下载中显速度；已暂停显「已暂停」（v0.3 票 09）；转换两态显「等待转换」/
            //「转换中 x%」（票 22：转码速度波动大，不显速度/剩余，百分比来自 ffmpeg -progress；
            // 探不到时长就只显「转换中…」）。
            text: row.retrying ? row.queueStatus : row.downloading ? row.speedText
                  : row.paused ? qsTr("已暂停")
                  : row.waitingConvert ? qsTr("等待转换")
                  : row.converting ? (row.progress >= 0
                                      ? qsTr("转换中 %1%").arg(Math.round(row.progress * 100))
                                      : qsTr("转换中…"))
                  : ""
            visible: !row.queueMode && (row.retrying || row.downloading || row.paused || row.waitingConvert || row.converting)
            color: Theme.fgMuted
            font.pixelSize: Theme.fontSizeBody
            font.weight: Theme.fontWeightRegular
            // 速度是数字列，等宽字形才不会每跳一次数字就晃一下。
            font.features: Theme.fontFeaturesTabular
            verticalAlignment: Text.AlignVCenter
            lineHeightMode: Text.FixedHeight
            lineHeight: Theme.lineHeightBody
        }

        Button {
            objectName: visible ? "loginSettings" : ""
            visible: row.failed && row.loginRequired
            text: qsTr("登录设置")
            onClicked: row.loginClicked()
        }

        Button {
            id: recover
            visible: (row.failed || (row.paused && (!row.playlist || row.missingSource))) && row.recoveryKey.length > 0
            text: row.playlist ? qsTr("提供 M3U8 地址") : qsTr("重新获取视频")
            onClicked: row.recoveryClicked(row.recoveryKey)
        }

        Button {
            id: downloadButton
            objectName: row.retrying ? "retryNow" : ""

            role: Button.Primary
            // 四种文案共用一个按钮、位置与尺寸都不动（ui.md：不换图标位置）：
            // 待下载是「下载」，失败之后同一个按钮就是「重试」，已暂停是「恢复」
            //（v0.3 票 09），排队中是禁用进行时。
            text: row.retrying ? qsTr("立即重试") : row.confirmDirect ? qsTr("核对直投")
                               : row.failed && recover.visible && !row.playlist ? qsTr("原地址重试") : row.failed ? qsTr("重试")
                               : row.queued ? qsTr("排队中…")
                               : row.paused ? (row.restartOnResume ? qsTr("从头下载") : qsTr("恢复")) : qsTr("下载")
            height: Theme.controlHeight
            enabled: (!row.queued || row.retrying) && !row.missingSource && !row.submissionUncertain
            visible: !row.previewOnly && !(row.queueMode && row.queued && !row.retrying) && !(recover.visible && row.missingSource)
                     && !row.downloading && !row.inLibrary && !row.waitingConvert && !row.converting
            onClicked: row.retrying ? row.retryClicked() : row.paused ? row.resumeClicked() : row.downloadClicked()
        }

        // 行内暂停/取消（v0.3 票 09，对齐 4KVD+）：下载中态速度旁并排常驻显形
        //（照库行三钮「不悬停才显形」先例）；已暂停态留取消（恢复是主按钮）。
        // 不支持的后端两钮灰掉 + 原因 tooltip：interactive 机制（票 22 先例），
        // 控件保持 enabled 悬停才活得下来，点击在这里拦。
        IconButton {
            id: pauseAction
            objectName: "pauseTask"

            glyph: Theme.iconPause
            text: qsTr("暂停")
            visible: row.downloading || row.retrying || (row.queueMode && row.queued)
            interactive: row.pauseSupported
            hint: interactive ? qsTr("暂停下载") : qsTr("此后端不支持断点续传")
            anchors.verticalCenter: parent.verticalCenter
            onClicked: if (interactive) row.pauseClicked()
        }

        IconButton {
            id: cancelAction
            objectName: row.retrying ? "cancelRetry" : ""

            glyph: Theme.iconCancel
            text: qsTr("取消下载")
            visible: row.downloading || row.paused || row.retrying || (row.queueMode && row.queued)
            interactive: row.pauseSupported
            hint: interactive ? qsTr("取消下载") : qsTr("此后端暂不支持取消")
            anchors.verticalCenter: parent.verticalCenter
            onClicked: if (interactive) row.cancelClicked()
        }
    }

    // 右端徽章簇（已处理徽章 + 数值列 + 出处徽章）：与行尾动作同一带、按行高垂直居中、
    // 钉在最右（ui.md 屏幕骨架 5 与条目行的密度：超宽屏靠固定列位扫读，徽章不跟在文字后面漂）。
    // 原挂元数据行与作者对齐，票 02 落地后真窗口复审改成按行高居中：徽章簇与行尾动作
    // 原先各在一个高度、都不在行的中线上，是行内最扎眼的错位。
    // Row 会跳过不可见的子项，所以已处理徽章隐去时不会在数值列右边留一个空洞。
    Row {
        id: rightCluster
        visible: !row.queueMode || row.showQueueChoice

        anchors.right: actionArea.left
        anchors.rightMargin: Theme.space3 + Math.max(0, row.actionColumnWidth - row.trailingSpace - actionArea.width)
        anchors.verticalCenter: summary.verticalCenter
        spacing: Theme.space2

        // 已处理徽章：12px 字、neutral.emphasis 底（ui.md 状态色表给这个 token 定的
        // 用处就是它）。它说的是「这一条已经在库里」，与出处徽章说的「由谁下的」是两件事。
        Rectangle {
            id: processedChip

            width: processedLabel.implicitWidth + Theme.space2 * 2
            height: Theme.lineHeightMeta
            radius: Theme.radiusSm
            color: Theme.neutralEmphasis
            visible: row.inLibrary || row.previewStatus.length > 0
            anchors.verticalCenter: parent.verticalCenter

            Text {
                id: processedLabel

                anchors.centerIn: parent
                text: row.previewStatus || qsTr("已处理")
                color: Theme.fgOnEmphasis
                font.pixelSize: Theme.fontSizeMeta
                font.weight: Theme.fontWeightRegular
                font.contextFontMerging: true
                lineHeightMode: Text.FixedHeight
                lineHeight: Theme.lineHeightMeta
            }
        }

        MetricColumn {
            text: row.sizeText
        }

        MetricColumn {
            text: row.resolutionText
        }

        MetricColumn {
            width: Theme.fpsColumnWidth
            text: row.fpsText
        }

        // 出处列：固定列宽、徽章列内右对齐。列宽按最长后端名 + 覆盖箭头 + 水印徽章预留
        // （Theme.provenanceColumnWidth），后端名长短只改变列内留白，不推着左边的
        // 已处理徽章与数值列逐行漂移；右对齐保住右端观感（水印徽章仍钉行右端）。
        Item {
            width: row.queueMode ? provenanceBadge.implicitWidth : Theme.provenanceColumnWidth
            height: provenanceBadge.implicitHeight

            ProvenanceBadge {
                id: provenanceBadge
                objectName: "backendChoice"

                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                backendName: row.backendName
                watermarkFree: row.watermarkFree
                choices: row.backendChoices
                choiceIndex: row.backendChoiceIndex
                onChoiceSelected: function (index) {
                    row.backendChoiceSelected(index)
                }
            }
        }
    }

    Column {
        id: queueMetrics
        visible: row.queueMode && !row.showQueueChoice
        anchors.right: actionArea.left
        anchors.rightMargin: Theme.space3
        anchors.verticalCenter: summary.verticalCenter
        spacing: Theme.space1
        width: row.width < 880 ? 104 : 168
        Text {
            objectName: row.retrying && row.queueMode ? "retryStatus" : ""
            text: row.queueStatus
            font.pixelSize: Theme.fontSizeMeta
            lineHeightMode: Text.FixedHeight
            lineHeight: Theme.lineHeightMeta
            font.features: Theme.fontFeaturesTabular
            font.contextFontMerging: true
            color: row.failed ? Theme.dangerFg : row.downloading || row.converting
                   ? Theme.accentFg : Theme.fgMuted
        }
        ProgressBar {
            width: parent.width
            visible: row.progress >= 0
            value: Math.max(0, row.progress)
        }
    }

    Column {
        id: textColumn

        anchors.left: thumbnail.right
        anchors.leftMargin: Theme.space3
        anchors.right: row.queueMode && !row.showQueueChoice ? queueMetrics.left : rightCluster.left
        anchors.rightMargin: Theme.space3
        anchors.verticalCenter: summary.verticalCenter
        spacing: 0

        Text {
            id: titleLabel

            width: textColumn.width
            text: row.title
            textFormat: Text.PlainText
            // 已处理 = 整行降到 fg.muted（ui.md 条目行的密度）。这一行上只有标题是
            // fg.default，作者、数值列与出处徽章本来就是 fg.muted，所以「整行降」落到
            // 实现上就是这一处换色——不给整行套 opacity：那会把已处理徽章的底与字
            // 一起冲淡，而契约要求那个徽章是看得见的标记。
            // 不划线、不加边框：12px 中文划掉会糊成一条线。
            color: row.inLibrary ? Theme.fgMuted : Theme.fgDefault
            font.pixelSize: Theme.fontSizeBody
            font.weight: row.queueMode ? Theme.fontWeightSemibold : Theme.fontWeightRegular
            font.contextFontMerging: true
            lineHeightMode: Text.FixedHeight
            lineHeight: Theme.lineHeightBody
            elide: Text.ElideRight
        }

        // 作者左对齐吃文字列的剩余宽度；缺的字段整格留空，不写「未知」。
        // 与数值列之间不写「·」分隔：数值列自带固定列位当边界。
        Text {
            id: authorLabel

            width: textColumn.width
            text: row.queueMode
                ? [row.platform, row.resolutionText, row.formatText, row.showQueueChoice ? "" : row.backendName, row.author,
                   row.sizeText].filter(Boolean).join("  ·  ")
                : row.inlineMetrics ? [row.author, row.sizeText, row.resolutionText, row.fpsText]
                                      .filter(Boolean).join("  ·  ") : row.author
            textFormat: Text.PlainText
            color: Theme.fgMuted
            font.pixelSize: Theme.fontSizeMeta
            font.weight: Theme.fontWeightRegular
            font.contextFontMerging: true
            lineHeightMode: Text.FixedHeight
            lineHeight: Theme.lineHeightMeta
            elide: Text.ElideRight
        }

        Text {
            visible: row.queueMode && row.downloading && text.length > 0
            width: textColumn.width
            text: [row.speedText, row.remainingText ? qsTr("剩余 %1").arg(row.remainingText) : ""]
                  .filter(Boolean).join("    ")
            color: Theme.accentFg
            font.pixelSize: Theme.fontSizeMeta
            lineHeightMode: Text.FixedHeight
            lineHeight: Theme.lineHeightMeta
            font.contextFontMerging: true
            font.features: Theme.fontFeaturesTabular
            elide: Text.ElideRight
        }

        // 失败原因占第三行：12px 字 / 16px 行高，三行合计 52px，仍在 64px 的行高里，
        // 所以行高不变、密度档不变。就地显示而不是走 toast——契约要求「可读原因 + 一键重试」
        // 留在原地。原因是适配器翻译好的两句话，这里原样显示，不拼后端原文。
        Text {
            id: failureLabel

            width: textColumn.width
            visible: (row.failed || row.missingSource || row.retrying) && row.failureReason.length > 0
            text: row.failureReason
            textFormat: Text.PlainText
            color: row.paused || row.retrying ? Theme.fgMuted : Theme.dangerFg
            font.pixelSize: Theme.fontSizeMeta
            font.weight: Theme.fontWeightRegular
            font.contextFontMerging: true
            lineHeightMode: Text.FixedHeight
            lineHeight: Theme.lineHeightMeta
            elide: Text.ElideRight
        }
    }
}

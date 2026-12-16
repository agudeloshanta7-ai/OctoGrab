import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic as C
import QtCore
import OctoGrab.UI

Window {
    id: root
    required property var session
    signal finished()
    title: qsTr("网页视频嗅探 · OctoGrab")
    width: 1100
    height: 720
    minimumWidth: 800
    minimumHeight: 560
    color: Theme.canvasDefault
    property int side: 380
    property bool folded: false
    property bool expanded: false
    property bool confirmed: false
    property bool maximizedBeforeVideo: false
    property string replaceKey
    readonly property var original: replaceKey ? session.webRecoveryInfo(replaceKey) : ({})
    property string notice
    property var rows: []
    // 只排序显示下标。编辑与确认始终持有原行号，新网页的资源只追加在数据尾部。
    readonly property var displayOrder: {
        const groups = new Map()
        rows.forEach((r, i) => {
            if (r.other && !expanded && !r.checked)
                return
            if (!groups.has(r.media.source))
                groups.set(r.media.source, [])
            groups.get(r.media.source).push(i)
        })
        let order = []
        groups.forEach(group => order = order.concat(group))
        return order
    }
    readonly property int chosen: rows.filter(r => r.checked).length
    readonly property int others: rows.filter(r => r.other).length
    readonly property int panelWidth: folded || browser.fullScreen ? 0 : Math.min(width - 410, Math.max(340, side))

    Settings {
        category: "WebVideoWindow"
        property alias panel: root.side
        property alias savedWidth: root.width
        property alias savedHeight: root.height
        property alias savedX: root.x
        property alias savedY: root.y
    }

    function present(address, key) {
        if (editor.visible || confirm.visible) {
            raise()
            requestActivate()
            return
        }
        if (visibility === Window.Minimized)
            showNormal()
        show()
        raise()
        requestActivate()
        folded = false
        replaceKey = key
        if (address)
            visit(address)
        else
            locationField.forceActiveFocus()
    }

    function visit(address) {
        notice = replaceKey ? qsTr("请重新播放，并点击对应视频的下载按钮") : ""
        locationField.text = address.trim()
        browser.proxyUrl = session.webProxyUrl
        browser.navigate(locationField.text)
    }

    // 以来源页和媒体地址去重。再次播放可刷新临时会话信息，保留用户修改。
    function discover(candidate) {
        const next = rows.slice()
        const i = next.findIndex(r => r.media.source === candidate.source && r.media.url === candidate.url)
        const other = (candidate.duration > 0 && candidate.duration < 30)
                      || /\/(ads?|preroll|preview)\//i.test(candidate.url)
        const entry = {media: candidate, other: other, checked: false, name: "", language: "", queued: false}
        if (i < 0)
            next.push(entry)
        else
            next[i] = Object.assign({}, next[i], {
                media: candidate, other: other,
                checked: next[i].checked && !candidate.restricted
            })
        rows = next
    }

    function available(r) {
        return (!r.queued || (!!replaceKey && original.url === r.media.url)) && !r.media.restricted
    }

    function change(i, patch) {
        const next = rows.slice()
        next[i] = Object.assign({}, next[i], patch)
        rows = next
    }

    function caption(r) {
        return r.name || r.media.title || r.media.domain
    }

    function submit(i) {
        const r = rows[i]
        if (!available(r))
            return qsTr("该资源当前不可下载")
        const data = Object.assign({}, r.media, {title: caption(r)})
        const error = session.downloadWebVideo(data, kind.currentIndex, quality.currentIndex,
                    container.currentIndex, codec.currentIndex, audio.currentIndex, r.language, replaceKey)
        if (error)
            return error
        replaceKey = ""
        change(i, {checked: false, queued: true})
        return ""
    }

    function download(i) {
        if (replaceKey) {
            edit(i, 4)
            return
        }
        notice = submit(i) || qsTr("已加入主窗口下载队列")
    }

    function batch() {
        let error = ""
        for (let i = 0; i < rows.length; ++i) {
            if (rows[i].checked)
                error = submit(i) || error
        }
        notice = error || qsTr("已加入主窗口下载队列")
    }

    onClosing: function(event) {
        if (chosen && !confirmed) {
            event.accepted = false
            folded = false
            confirm.open()
            return
        }
        browser.shutdown()
        rows = []
        finished()
    }

    component Label: Text {
        color: Theme.fgDefault
        font.pixelSize: Theme.fontSizeBody
        font.contextFontMerging: true
        elide: Text.ElideRight
        textFormat: Text.PlainText
        verticalAlignment: Text.AlignVCenter
    }

    Rectangle {
        id: nav
        width: parent.width
        height: browser.fullScreen ? 0 : 54
        visible: !browser.fullScreen
        color: Theme.canvasSubtle
        RowLayout {
            anchors.fill: parent
            anchors.margins: 10
            spacing: Theme.space2
            IconButton { glyph: "\ue72b"; hint: qsTr("后退"); onClicked: browser.back() }
            IconButton { glyph: "\ue72a"; hint: qsTr("前进"); onClicked: browser.forward() }
            IconButton { glyph: "\ue72c"; hint: qsTr("刷新"); onClicked: browser.reload() }
            TextField {
                id: locationField
                Layout.fillWidth: true
                placeholderText: qsTr("输入网页地址")
                selectByMouse: true
                onAccepted: root.visit(text)
            }
            Button { text: qsTr("前往"); onClicked: root.visit(locationField.text) }
            IconButton {
                glyph: "\ue8a0"
                hint: qsTr("展开或收起资源栏")
                onClicked: root.folded = !root.folded
            }
        }
    }

    WebVideoView {
        id: browser
        width: root.width - root.panelWidth
        y: nav.height
        height: root.height - y - status.height
        onAddressChanged: locationField.text = address
        onDiscovered: candidate => root.discover(candidate)
        onMetadataChanged: (source, url, duration, restricted) => {
            const i = root.rows.findIndex(r => r.media.source === source && r.media.url === url)
            if (i < 0)
                return
            const media = root.rows[i].media
            root.discover(Object.assign({}, media, {
                duration: duration > 0 ? duration : media.duration,
                restricted: restricted || media.restricted
            }))
        }
        onFullScreenChanged: {
            if (fullScreen) {
                root.maximizedBeforeVideo = root.visibility === Window.Maximized
                root.showFullScreen()
            } else if (root.maximizedBeforeVideo)
                root.showMaximized()
            else
                root.showNormal()
        }
    }

    Rectangle {
        id: status
        anchors.bottom: parent.bottom
        width: browser.width
        height: browser.fullScreen ? 0 : 44
        color: Theme.canvasSubtle
        visible: !browser.fullScreen
        Label {
            anchors.fill: parent
            anchors.leftMargin: Theme.space3
            anchors.rightMargin: Theme.space3
            color: browser.errorText ? Theme.dangerFg : Theme.fgMuted
            font.pixelSize: Theme.fontSizeMeta
            wrapMode: Text.Wrap
            text: browser.errorText || root.notice || qsTr("正在检测视频资源 · %1 项").arg(root.rows.length)
        }
    }

    Item {
        id: panel
        x: browser.width
        width: root.panelWidth
        visible: width > 0
        y: nav.height
        height: root.height - y
        RowLayout {
            id: head
            width: parent.width - 32
            x: 16
            height: 54
            Label {
                text: qsTr("视频资源  %1").arg(root.rows.length)
                font.weight: 600
                font.pixelSize: Theme.fontSizeSection
                Layout.fillWidth: true
            }
            Button {
                text: root.chosen ? qsTr("取消选择") : qsTr("全选")
                visible: !root.replaceKey
                onClicked: {
                    const select = !root.chosen
                    root.rows = root.rows.map(r => Object.assign({}, r, {
                        checked: select && root.available(r) && (!r.other || root.expanded)
                    }))
                }
            }
            IconButton {
                glyph: Theme.iconDelete
                hint: qsTr("清除未选候选")
                onClicked: {
                    browser.discardPending("", "")
                    root.rows = root.rows.filter(r => r.checked)
                }
            }
        }
        Button {
            id: more
            anchors.top: head.bottom
            x: 12
            visible: root.others > 0
            height: visible ? Theme.controlHeight : 0
            text: (root.expanded ? qsTr("收起其他资源") : qsTr("展开其他资源")) + " (" + root.others + ")"
            onClicked: root.expanded = !root.expanded
        }

        ListView {
            id: list
            anchors.top: more.bottom
            anchors.bottom: foot.top
            width: parent.width
            clip: true
            model: root.displayOrder.length
            C.ScrollBar.vertical: ScrollBar {}
            delegate: Rectangle {
                id: card
                required property int index
                readonly property int rowIndex: root.displayOrder[index] ?? -1
                readonly property var row: root.rows[rowIndex] || {media: {}}
                readonly property var media: row.media
                width: list.width
                readonly property bool firstOnPage: !index || root.rows[root.displayOrder[index - 1]]?.media.source !== media.source
                height: 98 + pageTitle.height
                color: row.checked ? Theme.accentMuted : Theme.canvasDefault
                Label {
                    id: pageTitle
                    x: 12
                    width: parent.width - 24
                    height: card.firstOnPage ? 26 : 0
                    visible: card.firstOnPage
                    text: (card.media.source || "").split(/[?#]/)[0].replace(/^(https?:\/\/)[^/]+@/, "$1")
                    color: Theme.fgMuted
                    font.pixelSize: Theme.fontSizeMeta
                }
                Item {
                    width: parent.width
                    y: pageTitle.height
                    height: 98

                    Rectangle {
                        width: 3
                        height: parent.height
                        color: Theme.accentFg
                        visible: !!card.media.currentPlaying && card.media.source === browser.address
                    }
                    MouseArea {
                        anchors.fill: parent
                        enabled: mark.enabled
                        onClicked: root.change(card.rowIndex, {checked: !card.row.checked})
                    }
                    CheckBox {
                        id: mark
                        x: 10
                        anchors.verticalCenter: parent.verticalCenter
                        width: 24
                        checked: !!card.row.checked
                        enabled: !root.replaceKey && root.available(card.row)
                        onClicked: root.change(card.rowIndex, {checked: mark.checked})
                    }
                    Rectangle {
                        id: pic
                        x: 40
                        y: 20
                        width: Math.min(96, parent.width * 0.25)
                        height: 56
                        radius: 5
                        clip: true
                        color: Theme.neutralMuted
                        Image {
                            id: cover
                            anchors.fill: parent
                            fillMode: Image.PreserveAspectCrop
                            source: card.media.thumbnail || ""
                        }
                        Label {
                            anchors.centerIn: parent
                            visible: cover.status !== Image.Ready
                            text: card.media.protocol || ""
                        }
                        Rectangle {
                            visible: card.media.duration > 0
                            anchors.right: parent.right
                            anchors.bottom: parent.bottom
                            width: duration.width + 8
                            height: 18
                            color: "#ad111111"
                            radius: 3
                            Label {
                                id: duration
                                anchors.centerIn: parent
                                text: Math.floor(card.media.duration / 60) + ":" + ("0" + Math.floor(card.media.duration % 60)).slice(-2)
                                color: "white"
                                font.pixelSize: 11
                            }
                        }
                    }
                    Column {
                        x: pic.x + pic.width + 10
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: 3
                        width: parent.width - x - 40
                        Label { width: parent.width; text: root.caption(card.row) || ""; font.weight: 600 }
                        Label {
                            width: parent.width
                            color: Theme.fgMuted
                            font.pixelSize: Theme.fontSizeMeta
                            text: root.summary(card.media) + (card.row.language ? " · " + card.row.language : "")
                        }
                        Label {
                            width: parent.width
                            font.pixelSize: Theme.fontSizeMeta
                            color: card.media.restricted ? Theme.dangerFg : card.row.queued ? Theme.successFg : Theme.fgMuted
                            text: card.media.restricted || (card.row.queued ? qsTr("已加入队列 · ") : "") + (card.media.domain || "")
                        }
                    }
                    Column {
                        x: parent.width - 36
                        y: 21
                        spacing: 3
                        IconButton {
                            glyph: "\ue712"
                            hint: qsTr("更多操作")
                            onClicked: menu.open()
                            Menu {
                                id: menu
                                x: parent.width - width
                                y: parent.height
                                MenuItem { text: qsTr("重命名"); enabled: root.available(card.row); onTriggered: root.edit(card.rowIndex, 0) }
                                MenuItem { text: qsTr("查看详细信息"); onTriggered: root.edit(card.rowIndex, 1) }
                                MenuItem {
                                    text: qsTr("选择音轨…")
                                    enabled: root.available(card.row) && !!card.media.audioLanguages?.length
                                    onTriggered: root.edit(card.rowIndex, 3)
                                }
                                MenuItem { text: qsTr("复制来源网页"); onTriggered: root.copyLink(card.media.source) }
                                MenuItem { text: qsTr("复制视频链接…"); onTriggered: root.edit(card.rowIndex, 2) }
                                MenuItem {
                                    text: qsTr("移除候选")
                                    onTriggered: {
                                        browser.discardPending(card.media.source, card.media.url)
                                        root.rows = root.rows.filter((r, i) => i !== card.rowIndex)
                                    }
                                }
                            }
                        }
                        IconButton {
                            glyph: "\ue896"
                            hint: root.replaceKey ? qsTr("用此视频重新下载") : qsTr("下载此视频")
                            enabled: root.available(card.row)
                            onClicked: root.download(card.rowIndex)
                        }
                    }
                }
                Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.borderMuted }
            }
            Column {
                anchors.centerIn: parent
                spacing: 10
                visible: !root.displayOrder.length
                Label { anchors.horizontalCenter: parent.horizontalCenter; text: root.others ? qsTr("已发现短片或预览") : qsTr("等待播放"); font.weight: 600 }
                Label { text: root.others ? qsTr("展开上方的其他资源查看") : qsTr("在左侧播放视频，资源会出现在这里"); color: Theme.fgMuted; font.pixelSize: Theme.fontSizeMeta }
            }
        }
        Rectangle {
            id: foot
            width: parent.width
            height: 220
            anchors.bottom: parent.bottom
            color: Theme.canvasSubtle
            GridLayout {
                anchors.fill: parent
                anchors.margins: 14
                columns: 2
                columnSpacing: 14
                rowSpacing: 6
                Label { text: qsTr("类型") }
                ComboBox { id: kind; model: root.session.mediaTypeLabels; Layout.fillWidth: true }
                Label { text: qsTr("质量") }
                ComboBox { id: quality; model: root.session.qualityTierLabels; Layout.fillWidth: true; enabled: !kind.currentIndex }
                Label { text: qsTr("格式") }
                ComboBox { id: container; model: root.session.formatContainerLabels; Layout.fillWidth: true; visible: !kind.currentIndex }
                ComboBox { id: audio; model: root.session.formatAudioLabels; Layout.fillWidth: true; visible: !!kind.currentIndex }
                Label { text: qsTr("编码"); visible: !kind.currentIndex }
                ComboBox { id: codec; model: root.session.formatCodecLabels; Layout.fillWidth: true; visible: !kind.currentIndex }
                Button {
                    text: root.replaceKey ? qsTr("取消重新获取，返回普通下载") : qsTr("下载所选 (%1)").arg(root.chosen)
                    role: root.replaceKey ? Button.Default : Button.Primary
                    Layout.fillWidth: true
                    Layout.columnSpan: 2
                    enabled: !!root.replaceKey || root.chosen > 0
                    onClicked: {
                        if (root.replaceKey)
                            root.replaceKey = ""
                        else
                            root.batch()
                    }
                }
            }
        }
        Rectangle { width: 1; height: parent.height; color: Theme.borderDefault }
        MouseArea {
            width: 6
            height: parent.height
            cursorShape: Qt.SplitHCursor
            activeFocusOnTab: true
            Accessible.name: qsTr("调整资源栏宽度")
            Keys.onLeftPressed: root.side = Math.min(root.width - 410, root.panelWidth + 16)
            Keys.onRightPressed: root.side = Math.max(340, root.panelWidth - 16)
            Rectangle { width: 3; height: parent.height; color: Theme.accentFg; visible: parent.activeFocus }
            onPositionChanged: mouse => {
                if (pressed)
                    root.side = Math.max(340, Math.min(root.width - 410, root.width - mapToItem(root.contentItem, mouse.x, 0).x))
            }
        }
    }
    Component.onCompleted: {
        kind.currentIndex = session.mediaTypeIndex
        quality.currentIndex = session.qualityTierIndex
        container.currentIndex = session.formatContainerIndex
        codec.currentIndex = session.formatCodecIndex
        audio.currentIndex = session.formatAudioIndex
    }

    function summary(media) {
        const heights = media.heights || []
        return (media.protocol || "") + (heights.length ? " · " + heights.join("p / ") + "p" : "")
    }

    TextInput { id: clipboard; visible: false }
    function copyLink(link) {
        clipboard.text = link
        clipboard.selectAll()
        clipboard.copy()
        clipboard.clear()
    }

    function edit(i, mode) {
        const r = rows[i]
        editor.idx = i
        editor.mode = mode
        nameField.text = caption(r)
        language.model = [qsTr("跟随清单")].concat(Array.from(r.media.audioLanguages || []))
        language.currentIndex = Math.max(0, language.model.indexOf(r.language))
        editor.open()
    }

    C.Dialog {
        id: confirm
        parent: root.contentItem
        x: root.width - width - 16
        y: 100
        title: qsTr("放弃未下载的选择？")
        modal: true
        standardButtons: C.Dialog.Ok | C.Dialog.Cancel
        onAccepted: {
            root.confirmed = true
            root.close()
        }
    }
    C.Dialog {
        id: editor
        property int idx: 0
        property int mode: 0
        readonly property var row: root.rows[idx]
        parent: root.contentItem
        x: root.width - width - 12
        y: 112
        width: 312
        modal: true
        title: [qsTr("重命名"), qsTr("详细信息"), qsTr("复制视频链接"), qsTr("选择音轨"), qsTr("重新获取视频")][mode]
        standardButtons: C.Dialog.Ok | C.Dialog.Cancel
        contentItem: Column {
            TextField { id: nameField; width: parent.width; visible: !editor.mode; selectByMouse: true }
            ComboBox { id: language; width: parent.width; visible: editor.mode === 3 }
            Label {
                width: parent.width
                visible: editor.mode !== 0 && editor.mode !== 3
                wrapMode: Text.Wrap
                maximumLineCount: editor.mode === 4 ? 16 : 10
                text: editor.mode === 2 ? qsTr("链接可能包含临时授权信息，请勿分享给他人。")
                      : editor.mode === 4 ? qsTr("原任务（%1）\n%2\n\n新视频（%3）\n%4\n\n确认替换原任务并从头下载？")
                        .arg(root.original.domain || "").arg((root.original.title || "").slice(0, 60))
                        .arg(editor.row?.media.domain || "").arg(editor.row ? root.caption(editor.row).slice(0, 60) : "")
                      : editor.row ? root.caption(editor.row) + "\n" + root.summary(editor.row.media)
                        + "\n" + editor.row.media.domain + "\n" + (editor.row.media.restricted || "") : ""
            }
        }
        onAccepted: {
            if (mode === 0 && nameField.text.trim())
                root.change(idx, {name: nameField.text.trim()})
            if (mode === 2)
                root.copyLink(row.media.url)
            if (mode === 3)
                root.change(idx, {language: language.currentIndex > 0 ? language.currentText : ""})
            if (mode === 4)
                root.notice = root.submit(idx) || qsTr("已重新加入主窗口下载队列")
        }
    }
}

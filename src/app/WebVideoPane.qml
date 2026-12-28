import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic as C
import QtCore
import OctoGrab.UI

Rectangle {
    id: root
    required property var session
    signal finished()
    signal foldRequested()
    readonly property var host: Window.window
    readonly property bool videoFullScreen: browser.fullScreen && !confirm.visible
    readonly property bool compact: width < 750
    color: Theme.canvasDefault
    clip: true
    property int side: 380
    property bool folded: false
    property bool showResources: false
    property bool expanded: false
    required property bool exitPromptVisible
    property bool maximizedBeforeVideo: false
    property string replaceKey
    property var original: ({})
    property int recoveryRound: 0
    function episodeLabel(info) {
        return info.episodeNumber ? [qsTr("第 %1 集").arg(info.episodeNumber), info.show?.slice(0, 24)]
                                    .filter(Boolean).join(" · ") : ""
    }
    onReplaceKeyChanged: if (!replaceKey) original = ({})
    property string notice
    property var rows: []
    property var previewMedia: null
    CandidatePreview { id: sample }
    function openPreview(media) {
        previewMedia = media
        if (!media.restricted)
            sample.start(media, session.previewTool(), session.previewProxy())
    }
    onPreviewMediaChanged: if (!previewMedia || previewMedia.restricted) sample.cancel()
    onRowsChanged: {
        if (!previewMedia)
            return
        const row = rows.find(r => r.media.url === previewMedia.url && r.media.source === previewMedia.source)
        const next = row?.media
        if (!next || next.attempt !== previewMedia.attempt || next.cookie !== previewMedia.cookie
                || next.userAgent !== previewMedia.userAgent || next.protocol !== previewMedia.protocol)
            previewMedia = null
        else
            previewMedia = next
    }
    property bool reviewOptions: false
    onSelectingChanged: {
        previewMedia = null
        reviewOptions = false
    }
    onVisibleChanged: if (!visible) previewMedia = null
    onPanelWidthChanged: if (!panelWidth) previewMedia = null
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
    readonly property int pending: chosen + episodes.pending
    readonly property EpisodeSelection episodes: EpisodeSelection {}
    readonly property EpisodeAcquisition acquisition: EpisodeAcquisition {
        onEpisodeQueued: number => root.episodes.editAvailableByNumber(number, {checked:false})
        onCandidateQueued: url => {
            root.rows = root.rows.map(r => r.media.url === url
                ? Object.assign({}, r, {checked:false, queued:true}) : r)
        }
        onResultsChanged: {
            if (!root.selecting || !root.previewMedia)
                return
            const media = root.previewMedia
            const next = results[episodePanel.reviewIndex]?.candidates.find(c =>
                c.url === media.url && c.source === media.source && c.attempt === media.attempt)
            if (next?.restricted)
                root.previewMedia = next
        }
        onSwitchPage: (token, page, label, row, show) => browser.switchEpisode(token, page, label, row, show)
        onOpenPage: (token, page, href) => browser.openEpisode(token, page, href)
        onReleased: browser.releaseEpisode()
    }
    Timer {
        running: root.acquisition.running
        repeat: true
        interval: 300
        onTriggered: browser.sampleEpisode(root.acquisition.token)
    }
    property bool selecting: false
    readonly property int others: rows.filter(r => r.other).length
    readonly property int panelWidth: videoFullScreen ? 0 : compact ? (showResources ? width : 0)
                                     : folded ? 0 : Math.min(width - 410, Math.max(340, side))

    Settings {
        category: "WebVideoWindow"
        property alias panel: root.side
    }

    function present(address, key) {
        if (editor.visible || confirm.visible)
            return
        if (acquisition.active && !replaceKey && !address && !key) {
            selecting = true
            folded = false
            showResources = true
            return
        }
        if (key)
            acquisition.pauseForRecovery()
        else if (address)
            acquisition.pause(acquisition.token)
        if (address || key) {
            folded = false
            showResources = false
            replaceKey = key
            selecting = false
            if (key) {
                original = session.webRecoveryInfo(key)
                ++recoveryRound
                previewMedia = null
                browser.discardPending("", "")
            }
        }
        if (address)
            visit(address)
        else if (locationField.visible) {
            if (key) {
                locationField.clear()
                notice = qsTr("未保存来源页。请粘贴网页地址，重新播放并确认视频。") + episodeLabel(original)
            }
            locationField.forceActiveFocus()
        }
    }

    function visit(address) {
        acquisition.pause(acquisition.token)
        notice = replaceKey ? qsTr("请重新播放，并点击对应视频的下载按钮。") + episodeLabel(original) : ""
        locationField.text = address.trim()
        browser.proxyUrl = session.webProxyUrl
        browser.navigate(locationField.text)
    }

    // 以来源页和媒体地址去重。再次播放可刷新临时会话信息，保留用户修改。
    function discover(candidate) {
        if (candidate.attempt)
            acquisition.observe(candidate.attempt, candidate)
        updateResource(candidate, replaceKey ? recoveryRound : 0)
    }

    function updateResource(candidate, round) {
        const next = rows.slice()
        const i = next.findIndex(r => r.media.source === candidate.source && r.media.url === candidate.url)
        if (i >= 0 && next[i].round === round && next[i].media.attempt === candidate.attempt) {
            // 重读主清单不一定重读子清单。只沿用已核实的限制和时长，不沿用旧凭据或集号。
            const {restricted, duration} = next[i].media
            candidate = acquisition.mergeMedia({restricted, duration}, candidate)
        }
        const other = (candidate.duration > 0 && candidate.duration < 30)
                      || /\/(ads?|preroll|preview)\//i.test(candidate.url)
        const entry = {media: candidate, round, other: other, checked: false, name: "", language: "",
                       queued: acquisition.queuedUrls.includes(candidate.url)}
        if (i < 0)
            next.push(entry)
        else
            next[i] = Object.assign({}, next[i], {
                media: candidate, other: other, round: round ?? next[i].round,
                checked: next[i].checked && !candidate.restricted
            })
        rows = next
    }

    function available(r) {
        return !!r && (!replaceKey || r.round === recoveryRound)
            && (!r.queued || (!!replaceKey && original.url === r.media.url)) && !r.media.restricted
    }

    function change(i, patch) {
        const next = rows.slice()
        next[i] = Object.assign({}, next[i], patch)
        rows = next
    }

    function caption(r) {
        return r.name || r.media.title || r.media.domain
    }

    function enqueue(media, title, language, key, episode = null) {
        const data = Object.assign({}, media, {title})
        if (episode) {
            data.episodeNumber = episode.number
            data.episodeId = episode.episodeId || ""
            data.seasonId = episode.seasonId || ""
            data.show = acquisition.show
        }
        return session.downloadWebVideo(data, kind.currentIndex, quality.currentIndex,
                    container.currentIndex, codec.currentIndex, audio.currentIndex, language, key)
    }

    function submitEpisodes() {
        if (!selecting || replaceKey)
            return
        acquisition.submit(r => enqueue(r.match, r.row.name?.trim() || r.row.title
            || qsTr("%1 第 %2 集").arg(acquisition.show).arg(r.row.number).trim(), r.language, "", r.row))
    }

    function matchedEpisode(media) {
        return acquisition.results.find(result => result.match?.url === media.url
                                        && result.match.source === media.source)
    }

    function submit(i, confirmed = null) {
        const r = rows[i]
        if (replaceKey || confirmed) {
            const current = session.webRecoveryInfo(replaceKey)
            if (!replaceKey || !confirmed || editor.snapshot !== r?.media || current.revision !== original.revision
                    || current.paused !== original.paused || current.url !== original.url)
                return qsTr("原任务或候选已变化，请重新核对。")
        }
        if (!available(r))
            return qsTr("该资源当前不可下载")
        const known = confirmed ? null : matchedEpisode(r.media)
        const error = enqueue(confirmed || r.media, caption(r), r.language, replaceKey, known?.row)
        if (error)
            return error
        replaceKey = ""
        acquisition.markQueued(r.media.url)
        return ""
    }

    function download(i) {
        if (replaceKey) {
            if (!available(rows[i]))
                return
            const media = rows[i].media
            const known = matchedEpisode(media)
            const number = media.episodeNumber || known?.row.number
            if (original.episodeNumber && number && original.episodeNumber !== number) {
                notice = qsTr("候选为第 %1 集，不能替换第 %2 集。").arg(number).arg(original.episodeNumber)
                return
            }
            editor.candidate = media
            if (known && !media.seasonId && (!media.episodeNumber || media.episodeNumber === known.row.number)) {
                editor.candidate = Object.assign({}, media, {episodeNumber:number, show:media.show || acquisition.show,
                    episodeId:media.episodeId || known.row.episodeId, seasonId:known.row.seasonId})
            }
            editor.snapshot = media
            edit(i, 4)
            return
        }
        notice = submit(i) || qsTr("已加入主窗口下载队列")
    }

    function batch() {
        if (replaceKey)
            return
        let error = ""
        for (let i = 0; i < rows.length; ++i) {
            if (rows[i].checked)
                error = submit(i) || error
        }
        notice = error || qsTr("已加入主窗口下载队列")
    }

    function shutdown() {
        previewMedia = null
        acquisition.reset()
        browser.shutdown()
    }

    function requestClose() {
        if (pending) {
            editor.close()
            folded = false
            showResources = true
            confirm.open()
            return
        }
        shutdown()
        finished()
    }

    Keys.onEscapePressed: event => {
        event.accepted = !browser.fullScreen && !editor.visible && !confirm.visible
        if (event.accepted)
            root.foldRequested()
    }

    component Label: Text {
        color: Theme.fgDefault
        font.pixelSize: Theme.fontSizeBody
        font.contextFontMerging: true
        lineHeightMode: Text.FixedHeight
        lineHeight: font.pixelSize === Theme.fontSizeMeta ? Theme.lineHeightMeta
                  : font.pixelSize === Theme.fontSizeSection ? Theme.lineHeightSection : Theme.lineHeightBody
        elide: Text.ElideRight
        textFormat: Text.PlainText
        verticalAlignment: Text.AlignVCenter
    }

    Rectangle {
        id: heading
        width: parent.width
        height: root.videoFullScreen ? 0 : Theme.controlHeight + Theme.space3 * 2
        visible: !root.videoFullScreen
        color: Theme.canvasSubtle
        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: Theme.space4
            anchors.rightMargin: Theme.space4 + Theme.hitAreaToolbar + Theme.space2
            spacing: Theme.space2
            Label {
                text: qsTr("网页视频嗅探")
                font.pixelSize: Theme.fontSizeSection
                font.weight: Theme.fontWeightSemibold
                Layout.fillWidth: true
            }
            Button {
                objectName: "togglePanel"
                text: root.panelWidth ? (root.compact ? qsTr("返回网页") : qsTr("收起资源栏"))
                                      : root.acquisition.hint || qsTr("视频资源 (%1)").arg(root.rows.length)
                onClicked: {
                    if (root.compact)
                        root.showResources = !root.showResources
                    else
                        root.folded = !root.folded
                }
            }
            Button {
                role: Button.Ghost
                text: qsTr("结束会话")
                onClicked: root.requestClose()
            }
        }
        Rectangle {
            anchors.bottom: parent.bottom
            width: parent.width
            height: Theme.borderWidth
            color: Theme.borderDefault
        }
    }

    Rectangle {
        id: nav
        y: heading.height
        width: browser.width
        height: root.videoFullScreen ? 0 : 54
        visible: !root.videoFullScreen && width > 0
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
        }
    }

    WebVideoView {
        id: browser
        recovering: !!root.replaceKey
        width: root.width - root.panelWidth
        y: nav.y + nav.height
        height: Math.max(0, root.height - y - status.height)
        visible: width > 0 && !confirm.visible && !discard.visible && !editor.visible && !root.exitPromptVisible
        onAddressChanged: {
            locationField.text = address
            if (root.episodes.groups.length && !root.acquisition.active)
                root.episodes.read("", "", [])
        }
        onInterrupted: token => root.acquisition.pause(token)
        onPlaybackRead: (token, info, groups) => {
            const a = root.acquisition
            const group = groups.find(g => g.label === a.label)
            const current = group?.items.filter(r => r.active) || []
            const targets = group?.items.filter(r => r.number === a.target.number) || []
            const unique = !a.samePage || targets.length === 1
            info.seasonId = group?.seasonId
            info.episodeId = targets.length === 1 ? targets[0].episodeId
                           : current.length === 1 && current[0].number === a.target.number ? current[0].episodeId : ""
            info.active = unique && current.length === 1 && current[0].href === (a.samePage ? "" : info.page)
                          ? current[0].number : 0
            a.sample(token, info)
            // 已经在播时不再点击，直接核对同页已发现的播放资源。
            if (a.running && a.samePage && info.initial && !info.clicked && info.active === a.target.number
                    && info.episode === info.active) {
                for (const {media} of root.rows) {
                    if (media.url === info.src || (media.protocol === "HLS" && !media.attempt))
                        a.observe(token, media)
                }
            }
        }
        onDiscovered: candidate => root.discover(candidate)
        onEpisodesRead: (page, site, show, groups) => root.episodes.read(page, show, groups, site)
        onMetadataChanged: (source, url, duration, restricted, attempt) => {
            // 资源栏可能已清空，或同页的相同地址已换到另一次获取。
            const metadata = {source, url, duration, restricted}
            root.acquisition.metadata(attempt, metadata)
            const i = root.rows.findIndex(r => r.media.source === source && r.media.url === url)
            if (i < 0)
                return
            const media = root.rows[i].media
            if (media.attempt !== attempt)
                return
            root.updateResource(root.acquisition.mergeMedia(media, metadata))
        }
        onFullScreenChanged: {
            if (fullScreen) {
                root.maximizedBeforeVideo = root.host.visibility === Window.Maximized
                root.host.showFullScreen()
            } else if (root.maximizedBeforeVideo)
                root.host.showMaximized()
            else
                root.host.showNormal()
        }
    }

    Column {
        anchors.centerIn: browser
        visible: browser.visible && !browser.address && browser.height > height
        spacing: Theme.space3
        Rectangle {
            anchors.horizontalCenter: parent.horizontalCenter
            visible: browser.height > 240
            width: 72
            height: 52
            radius: Theme.radiusLg
            color: Theme.accentMuted
            border.color: Theme.accentFg
            Text {
                anchors.centerIn: parent
                text: Theme.iconPlay
                font.family: Theme.fontFamilyIcon
                font.pixelSize: Theme.fontSizeDisplay
                color: Theme.accentFg
            }
        }
        Label {
            anchors.horizontalCenter: parent.horizontalCenter
            text: qsTr("打开网页，播放视频")
            font.pixelSize: Theme.fontSizePageTitle
            font.weight: Theme.fontWeightSemibold
        }
        Label {
            anchors.horizontalCenter: parent.horizontalCenter
            text: qsTr("播放时自动查找 HLS 和 MP4 视频资源")
            color: Theme.fgMuted
        }
        Button {
            anchors.horizontalCenter: parent.horizontalCenter
            role: Button.Primary
            text: qsTr("粘贴链接并前往")
            onClicked: {
                const link = root.session.clipboardUrl()
                if (link)
                    root.visit(link)
                else {
                    root.notice = qsTr("剪贴板中没有网页链接，请在上方输入网址。")
                    locationField.forceActiveFocus()
                }
            }
        }
    }

    Rectangle {
        id: status
        anchors.bottom: parent.bottom
        width: root.compact ? root.width : browser.width
        height: root.videoFullScreen ? 0 : 44
        color: Theme.canvasSubtle
        visible: !root.videoFullScreen && width > 0
        Label {
            anchors.fill: parent
            anchors.leftMargin: Theme.space3
            anchors.rightMargin: Theme.space3
            color: browser.errorText ? Theme.dangerFg : Theme.fgMuted
            font.pixelSize: Theme.fontSizeMeta
            wrapMode: Text.Wrap
            text: browser.errorText || root.notice || (browser.address
                ? qsTr("正在检测视频资源 · %1 项").arg(root.rows.length)
                : qsTr("收起面板可保留网页和已选资源"))
        }
    }

    Item {
        id: panel
        x: browser.width
        width: root.panelWidth
        visible: width > 0
        y: heading.height
        height: root.height - y - (root.compact ? status.height : 0)
        RowLayout {
            id: head
            width: parent.width - 32
            x: 16
            height: 54
            Button {
                objectName: "resourcesTab"
                text: qsTr("资源 (%1)").arg(root.rows.length)
                role: root.selecting ? Button.Ghost : Button.Default
                onClicked: root.selecting = false
            }
            Button {
                objectName: "episodesTab"
                visible: !root.replaceKey
                text: qsTr("选集")
                role: root.selecting ? Button.Default : Button.Ghost
                onClicked: {
                    root.selecting = true
                    if (!root.acquisition.active)
                        browser.readEpisodes()
                }
            }
            Item { Layout.fillWidth: true }
            Button {
                objectName: "reviewOptions"
                visible: root.selecting && root.acquisition.state === "done" && !preview.visible
                text: root.reviewOptions ? qsTr("返回核对") : qsTr("下载参数")
                onClicked: root.reviewOptions = !root.reviewOptions
            }
            Button {
                text: root.chosen ? qsTr("取消选择") : qsTr("全选")
                visible: !root.replaceKey && !root.selecting
                enabled: root.chosen > 0 || root.displayOrder.some(i => root.available(root.rows[i]))
                onClicked: {
                    const select = !root.chosen
                    root.rows = root.rows.map(r => Object.assign({}, r, {
                        checked: select && root.available(r) && (!r.other || root.expanded)
                    }))
                }
            }
            IconButton {
                objectName: "clearCandidates"
                glyph: Theme.iconDelete
                hint: qsTr("清除未选候选")
                visible: !root.selecting
                enabled: root.rows.length > root.chosen
                onClicked: {
                    browser.discardPending("", "")
                    root.rows = root.rows.filter(r => r.checked)
                }
            }
        }
        EpisodePanel {
            id: episodePanel
            anchors.fill: parent
            anchors.margins: Theme.space3
            anchors.topMargin: head.height
            visible: root.selecting && !preview.visible && !root.reviewOptions
            onPreviewRequested: media => root.openPreview(media)
            onSubmitRequested: root.submitEpisodes()
            onDiscardRequested: discard.open()
            selection: root.episodes
            acquisition: root.acquisition
            onResumeRequested: root.acquisition.resume(root.acquisition.samePage || browser.address === root.acquisition.target.href)
            onRefresh: browser.readEpisodes()
        }
        Button {
            id: more
            anchors.top: head.bottom
            x: 12
            visible: root.others > 0 && !root.selecting
            height: visible ? Theme.controlHeight : 0
            text: (root.expanded ? qsTr("收起其他资源") : qsTr("展开其他资源")) + " (" + root.others + ")"
            onClicked: root.expanded = !root.expanded
        }

        ListView {
            id: list
            visible: !root.selecting
            anchors.top: more.bottom
            anchors.bottom: preview.visible ? preview.top : foot.top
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
                        color: Theme.neutralMuted
                        Image {
                            id: cover
                            clip: true
                            anchors.fill: parent
                            fillMode: Image.PreserveAspectCrop
                            source: card.media.thumbnail || ""
                        }
                        Rectangle {
                            anchors.fill: parent
                            visible: cover.status === Image.Ready
                            color: Theme.thumbnailScrim
                            Label {
                                anchors.horizontalCenter: parent.horizontalCenter
                                text: qsTr("网页封面")
                                color: Theme.fgOnEmphasis
                                font.pixelSize: Theme.fontSizeMeta
                            }
                        }
                        Button {
                            id: previewButton
                            objectName: "preview" + card.rowIndex
                            anchors.fill: parent
                            text: qsTr("预览")
                            contentItem: Label {
                                horizontalAlignment: Text.AlignHCenter
                                text: previewButton.text
                                scale: previewButton.pressAmount
                                color: cover.status === Image.Ready ? Theme.fgOnEmphasis : Theme.fgDefault
                            }
                            role: cover.status === Image.Ready ? Button.Ghost : Button.Default
                            onClicked: root.openPreview(card.media)
                        }
                        Rectangle {
                            visible: card.media.duration > 0 && !card.media.restricted
                            anchors.right: parent.right
                            anchors.bottom: parent.bottom
                            width: duration.width + 8
                            height: 18
                            color: Theme.thumbnailScrim
                            radius: 3
                            Label {
                                id: duration
                                font.features: Theme.fontFeaturesTabular
                                anchors.centerIn: parent
                                text: root.durationText(card.media.duration)
                                color: Theme.fgOnEmphasis
                                font.pixelSize: Theme.fontSizeMeta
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
                                    enabled: !root.replaceKey && root.available(card.row) && !!card.media.audioLanguages?.length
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
                Label { text: root.others ? qsTr("展开上方的其他资源查看") : qsTr("在网页中播放视频，资源会出现在这里"); color: Theme.fgMuted; font.pixelSize: Theme.fontSizeMeta }
            }
        }
        Rectangle {
            id: preview
            readonly property var media: root.previewMedia || ({})
            readonly property real seconds: sample.seconds || media.duration || 0
            visible: !!root.previewMedia
            width: parent.width
            height: content.implicitHeight + Theme.space3 * 2
            anchors.bottom: parent.bottom
            color: Theme.canvasSubtle
            ColumnLayout {
                id: content
                anchors.fill: parent
                anchors.margins: Theme.space3
                spacing: Theme.space2
                Label {
                    Layout.fillWidth: true
                    text: preview.media.title || preview.media.domain || ""
                    font.weight: Theme.fontWeightSemibold
                }
                Image {
                    objectName: "previewFrame"
                    Layout.alignment: Qt.AlignHCenter
                    Layout.preferredWidth: 160
                    Layout.preferredHeight: 90
                    fillMode: Image.PreserveAspectFit
                    cache: false
                    visible: !!sample.frame
                    source: sample.frame
                }
                Label {
                    objectName: "previewStatus"
                    Layout.fillWidth: true
                    font.features: Theme.fontFeaturesTabular
                    wrapMode: Text.Wrap
                    text: preview.media.restricted || ((sample.error ? qsTr("%1。请回来源页核对。").arg(sample.error)
                          : (sample.frame ? qsTr("视频画面")
                          : qsTr("正在获取画面…"))) + (preview.seconds > 0 ? " · " + root.durationText(preview.seconds) : ""))
                }
                Label {
                    Layout.fillWidth: true
                    color: Theme.fgMuted
                    font.pixelSize: Theme.fontSizeMeta
                    wrapMode: Text.Wrap
                    maximumLineCount: 2
                    text: root.summary(preview.media) + (preview.media.audioLanguages?.length
                          ? " · " + preview.media.audioLanguages.join(" / ") : "")
                }
                RowLayout {
                    spacing: Theme.space2
                    Button {
                        objectName: "previewSource"
                        text: qsTr("回来源页核对")
                        enabled: !!preview.media.source
                        onClicked: {
                            const page = preview.media.source
                            root.previewMedia = null
                            root.showResources = false
                            if (browser.address !== page)
                                root.visit(page)
                        }
                    }
                    Item { Layout.fillWidth: true }
                    Button {
                        objectName: "closePreview"
                        text: sample.frame || sample.error || preview.media.restricted ? qsTr("关闭预览") : qsTr("取消预览")
                        onClicked: root.previewMedia = null
                    }
                }
            }
        }
        Rectangle {
            id: foot
            visible: (!root.selecting || root.reviewOptions) && !preview.visible
            width: parent.width
            readonly property bool twoPairs: root.compact && panel.width >= 480
            height: root.replaceKey ? 110 : twoPairs ? 136 : 220
            anchors.bottom: root.selecting ? undefined : parent.bottom
            anchors.top: root.selecting ? head.bottom : undefined
            color: Theme.canvasSubtle
            GridLayout {
                visible: !root.replaceKey
                anchors.fill: parent
                anchors.margins: Theme.space3
                anchors.bottomMargin: submitButton.height + Theme.space5
                columns: foot.twoPairs ? 4 : 2
                columnSpacing: 14
                rowSpacing: 6
                Label { text: qsTr("类型") }
                ComboBox { id: kind; model: root.session.mediaTypeLabels; Layout.fillWidth: true }
                Label { text: qsTr("质量") }
                ComboBox { id: quality; objectName: "webQuality"; model: root.session.qualityTierLabels; Layout.fillWidth: true; enabled: !kind.currentIndex }
                Label { text: qsTr("格式") }
                ComboBox { id: container; model: root.session.formatContainerLabels; Layout.fillWidth: true; visible: !kind.currentIndex }
                ComboBox { id: audio; model: root.session.formatAudioLabels; Layout.fillWidth: true; visible: !!kind.currentIndex }
                Label { text: qsTr("编码"); visible: !kind.currentIndex }
                ComboBox { id: codec; model: root.session.formatCodecLabels; Layout.fillWidth: true; visible: !kind.currentIndex }
            }
            Label {
                visible: !!root.replaceKey
                x: Theme.space3
                y: Theme.space3
                width: parent.width - Theme.space5
                lineHeightMode: Text.FixedHeight
                lineHeight: Theme.lineHeightBody
                wrapMode: Text.Wrap
                maximumLineCount: 2
                text: root.episodeLabel(root.original) + " " + (root.original.title || "") + "\n" + qsTr("确认后沿用原任务参数，从头下载。")
            }
            Button {
                id: submitButton
                objectName: root.replaceKey ? "cancelRecovery" : ""
                visible: !root.selecting
                anchors.bottom: parent.bottom
                anchors.bottomMargin: Theme.space3
                x: Theme.space3
                width: parent.width - Theme.space5
                text: root.replaceKey ? qsTr("取消重新获取，返回普通下载") : qsTr("下载所选 (%1)").arg(root.chosen)
                role: root.replaceKey ? Button.Default : Button.Primary
                enabled: !!root.replaceKey || root.chosen > 0
                onClicked: {
                    if (root.replaceKey) {
                        root.replaceKey = ""
                        root.notice = ""
                    } else {
                        root.batch()
                    }
                }
            }
        }
        Rectangle { width: 1; height: parent.height; color: Theme.borderDefault }
        MouseArea {
            width: 6
            visible: !root.compact
            height: parent.height
            cursorShape: Qt.SplitHCursor
            activeFocusOnTab: true
            Accessible.name: qsTr("调整资源栏宽度")
            Keys.onLeftPressed: root.side = Math.min(root.width - 410, root.panelWidth + 16)
            Keys.onRightPressed: root.side = Math.max(340, root.panelWidth - 16)
            Rectangle { width: 3; height: parent.height; color: Theme.accentFg; visible: parent.activeFocus }
            onPositionChanged: mouse => {
                if (pressed)
                    root.side = Math.max(340, Math.min(root.width - 410, root.width - mapToItem(root, mouse.x, 0).x))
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

    function durationText(seconds) {
        return Math.floor(seconds / 60) + ":" + ("0" + Math.floor(seconds % 60)).slice(-2)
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

    Dialog {
        id: discard
        objectName: "discardReview"
        parent: root
        anchors.centerIn: parent
        width: Math.min(implicitWidth, root.width - Theme.space6)
        title: qsTr("清除获取结果并返回选集？")
        contentItem: ColumnLayout {
            spacing: Theme.space3
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: qsTr("将清除本批候选和音轨选择，保留勾选的集数和保存标题。")
            }
            RowLayout {
                spacing: Theme.space2
                Layout.alignment: Qt.AlignRight
                Button { text: qsTr("取消"); onClicked: discard.reject() }
                Button { text: qsTr("清除结果"); role: Button.Danger; onClicked: discard.accept() }
            }
        }
        onAccepted: root.acquisition.reset()
    }
    Dialog {
        id: confirm
        objectName: "confirmEnd"
        parent: root
        anchors.centerIn: parent
        width: Math.min(implicitWidth, root.width - Theme.space6)
        title: qsTr("结束网页嗅探会话？")
        contentItem: ColumnLayout {
            spacing: Theme.space3
            Label {
                Layout.fillWidth: true
                text: qsTr("还有 %1 项资源、%2 集未提交，结束后将清空选择。").arg(root.chosen).arg(root.episodes.pending)
                wrapMode: Text.Wrap
                color: Theme.fgMuted
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Button { text: qsTr("取消"); onClicked: confirm.reject() }
                Button {
                    text: qsTr("结束会话")
                    role: Button.Danger
                    onClicked: confirm.accept()
                }
            }
        }
        onAccepted: {
            root.rows = []
            root.episodes.reset()
            root.requestClose()
        }
    }
    Dialog {
        id: editor
        objectName: "candidateEditor"
        property var candidate: null
        property var snapshot: null
        onRejected: snapshot = candidate = null
        property int idx: 0
        property int mode: 0
        readonly property var row: root.rows[idx]
        parent: root
        anchors.centerIn: parent
        width: Math.min(implicitWidth, root.width - Theme.space6)
        title: [qsTr("重命名"), qsTr("详细信息"), qsTr("复制视频链接"), qsTr("选择音轨"), qsTr("重新获取视频")][mode]
        contentItem: Column {
            spacing: Theme.space3
            TextField { id: nameField; width: parent.width; visible: !editor.mode; selectByMouse: true }
            ComboBox { id: language; width: parent.width; visible: editor.mode === 3 }
            Label {
                objectName: "recoveryPrompt"
                width: parent.width
                visible: editor.mode !== 0 && editor.mode !== 3
                wrapMode: Text.Wrap
                maximumLineCount: editor.mode === 4 ? 16 : 10
                text: editor.mode === 2 ? qsTr("链接可能包含临时授权信息，请勿分享给他人。")
                      : editor.mode === 4 ? qsTr("原任务（%1）\n%2\n\n新视频（%3）\n%4\n\n请人工核对剧集和画面。%5")
                        .arg(root.original.domain || "").arg(root.episodeLabel(root.original) + " " + (root.original.title || "").slice(0, 40))
                        .arg(editor.candidate?.domain || "").arg(root.episodeLabel(editor.candidate || {}) + " "
                            + (editor.candidate?.title || "").slice(0, 40) + "\n" + (editor.candidate ? root.summary(editor.candidate) : ""))
                        .arg(root.original.paused ? qsTr("确认更新地址并保持暂停？恢复时将从头下载。")
                                                  : qsTr("确认按原任务参数从头下载？"))
                      : editor.row ? root.caption(editor.row) + "\n" + root.summary(editor.row.media)
                        + "\n" + editor.row.media.domain + "\n" + (editor.row.media.restricted || "") : ""
            }
            Row {
                anchors.right: parent.right
                spacing: Theme.space2
                Button { objectName: "rejectCandidate"; text: qsTr("取消"); visible: editor.mode !== 1; onClicked: editor.reject() }
                Button {
                    objectName: "acceptCandidate"
                    text: editor.mode === 2 ? qsTr("复制") : editor.mode === 4 ? qsTr("已核对，更新地址") : qsTr("确定")
                    role: Button.Primary
                    onClicked: editor.accept()
                }
            }
        }
        onAccepted: {
            if (mode === 0 && nameField.text.trim())
                root.change(idx, {name: nameField.text.trim()})
            if (mode === 2)
                root.copyLink(row.media.url)
            if (mode === 3)
                root.change(idx, {language: language.currentIndex > 0 ? language.currentText : ""})
            if (mode === 4) {
                const paused = root.original.paused
                root.notice = root.submit(idx, candidate) || (paused ? qsTr("地址已更新，任务仍暂停") : qsTr("已重新加入主窗口下载队列"))
                snapshot = candidate = null
            }
        }
    }
}

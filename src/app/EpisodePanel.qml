pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic as C
import OctoGrab.UI

ColumnLayout {
    id: panel
    required property EpisodeSelection selection
    required property EpisodeAcquisition acquisition
    readonly property bool done: acquisition.state === "done"
    property int reviewIndex: -1
    readonly property var review: done ? acquisition.results[reviewIndex] : null
    onReviewChanged: if (review?.status === "queued") reviewIndex = -1
    signal previewRequested(var media)
    signal discardRequested()
    signal submitRequested()
    onDoneChanged: if (!done) reviewIndex = -1
    readonly property bool samePage: selection.selected.every(r => !r.href)
    readonly property bool supported: samePage || selection.selected.every(r => !!r.href)
    signal resumeRequested()
    signal refresh()
    spacing: Theme.space2

    component Label: Text {
        Layout.fillWidth: true
        Layout.minimumWidth: 0
        textFormat: Text.PlainText
        elide: Text.ElideRight
        font.pixelSize: Theme.fontSizeBody
        lineHeightMode: Text.FixedHeight
        lineHeight: Theme.lineHeightBody
        font.contextFontMerging: true
        color: Theme.fgDefault
    }

    RowLayout {
        spacing: Theme.space2
        Label {
            font.weight: Theme.fontWeightSemibold
            text: panel.selection.group?.show || ""
        }
        Button { objectName: "refreshEpisodes"; visible: !panel.acquisition.active; text: qsTr("重新识别"); onClicked: panel.refresh() }
    }
    Label {
        visible: !panel.selection.recognized
        wrapMode: Text.Wrap
        color: Theme.fgMuted
        text: qsTr("未找到可区分集号的选集列表。请展开网页中的剧集后重新识别，或回到「资源」手选。")
    }
    ComboBox {
        objectName: "episodeGroup"
        Layout.fillWidth: true
        Layout.minimumWidth: 0
        visible: count > 0 && !panel.acquisition.active
        Accessible.name: qsTr("选择季和线路")
        // 下拉控件内部使用自动文本格式，网页标签不传入标记字符。
        model: panel.selection.groups.map(g => (g.stale ? qsTr("未对应 · ") : "")
               + g.site + " · " + g.label.replace(/</g, "＜"))
        currentIndex: panel.selection.current
        onActivated: index => panel.selection.current = index
    }
    RowLayout {
        spacing: Theme.space2
        visible: panel.selection.available.length > 0 && !panel.acquisition.active
        TextField {
            id: first
            objectName: "firstEpisode"
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            placeholderText: qsTr("起始集")
            Accessible.name: placeholderText
            onAccepted: last.forceActiveFocus()
        }
        Label { Layout.fillWidth: false; text: qsTr("至") }
        TextField {
            id: last
            objectName: "lastEpisode"
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            placeholderText: qsTr("结束集")
            Accessible.name: placeholderText
            onAccepted: panel.selection.selectRange(first.text, text)
        }
        Button {
            text: qsTr("选择范围")
            onClicked: panel.selection.selectRange(first.text, last.text)
        }
    }
    RowLayout {
        spacing: Theme.space2
        visible: panel.selection.rows.length > 0 && !panel.acquisition.active
        Label {
            color: Theme.accentFg
            text: qsTr("已选 %1 集").arg(panel.selection.selected.length)
        }
        Button {
            text: qsTr("全选")
            enabled: panel.selection.available.length > 0
            onClicked: panel.selection.selectAll(true)
        }
        Button {
            text: qsTr("清空")
            enabled: panel.selection.selected.length > 0
            onClicked: panel.selection.selectAll(false)
        }
    }
    Label {
        visible: text.length > 0 && !panel.acquisition.active
        color: Theme.dangerFg
        wrapMode: Text.Wrap
        maximumLineCount: 3
        text: {
            const s = panel.selection
            const other = s.pending - s.selected.length - s.unmatched
            return [s.feedback || (s.gaps && !s.group?.stale ? qsTr("未识别或有冲突：%1").arg(s.gaps) : ""),
                    s.unmatched ? qsTr("%1 集未对应，已保留，可重新识别或移除").arg(s.unmatched)
                        : s.group?.stale ? qsTr("当前组未找到，请重新识别或切换组") : "",
                    other ? qsTr("其他组另有 %1 集已选").arg(other) : ""].filter(Boolean).join("\n")
        }
    }
    RowLayout {
        spacing: Theme.space2
        visible: !panel.acquisition.active && panel.selection.selected.length > 0
        Label {
            wrapMode: Text.Wrap
            Layout.fillWidth: true
            text: !panel.supported ? qsTr("请将独立链接和同页选集分开获取。")
                 : (panel.samePage ? qsTr("将在当前页依次切换所选 %1 集，可能需要登录或播放。收起后继续，不会自动下载。")
                                   : qsTr("依次打开所选 %1 集，可能需要登录或播放。收起后继续，不会自动下载。"))
                   .arg(panel.selection.selected.length)
        }
        Button {
            objectName: "acquireEpisodes"
            text: qsTr("获取所选")
            visible: panel.supported
            onClicked: panel.acquisition.start(panel.selection.group.page, panel.selection.group.label,
                                                panel.selection.selected, panel.selection.group.show)
        }
    }
    Label {
        visible: panel.acquisition.active && !panel.done
        color: Theme.accentFg
        text: {
            const a = panel.acquisition
            return (a.hint || qsTr("正在获取第 %1 集").arg(a.target?.number ?? ""))
                    + (a.retryIndex >= 0 ? qsTr(" · 单集补取")
                       : qsTr(" · 已处理 %1/%2").arg(a.results.length).arg(a.batch.length))
        }
    }
    Label {
        visible: panel.acquisition.paused
        wrapMode: Text.Wrap
        text: panel.acquisition.canReviewLater ? qsTr("网页未提供完整集号。可继续检查，或留待核对，稍后手动选择正片。")
            : panel.samePage ? qsTr("请在原网页切到目标集并播放，再继续核对。") : qsTr("请登录或播放目标集，再继续核对。若已离开目标页，继续将重新打开本集。")
    }
    RowLayout {
        visible: panel.acquisition.active && !panel.review
        spacing: Theme.space2
        Label {
            objectName: "reviewCount"
            visible: panel.done
            wrapMode: Text.Wrap
            color: Theme.accentFg
            text: (panel.acquisition.accepted ? qsTr("%1 集已加入，").arg(panel.acquisition.accepted) : "")
                + qsTr("%1 集可提交，%2 集待处理").arg(panel.acquisition.ready.length)
                    .arg(panel.acquisition.batch.length - panel.acquisition.accepted - panel.acquisition.ready.length)
        }
        Button {
            objectName: "resumeEpisodes"
            text: qsTr("继续")
            visible: panel.acquisition.paused || panel.acquisition.state === "stopped"
            onClicked: panel.resumeRequested()
        }
        Button {
            objectName: "reviewLater"
            text: qsTr("留待核对")
            visible: panel.acquisition.canReviewLater
            onClicked: panel.acquisition.reviewLater()
        }
        Button { text: qsTr("跳过"); visible: panel.acquisition.paused; onClicked: panel.acquisition.skip() }
        Button {
            text: qsTr("停止")
            visible: panel.acquisition.running || panel.acquisition.paused
            onClicked: panel.acquisition.stop()
        }
        Button {
            visible: !panel.acquisition.running && !panel.acquisition.paused
            objectName: "returnToSelection"
            text: qsTr("返回选集")
            onClicked: panel.discardRequested()
        }
    }
    ListView {
        id: progress
        visible: panel.acquisition.active && !panel.review
        Layout.fillWidth: true
        Layout.fillHeight: true
        clip: true
        model: panel.acquisition.batch.length
        C.ScrollBar.vertical: ScrollBar {}
        currentIndex: panel.acquisition.retryIndex >= 0 ? panel.acquisition.retryIndex
                      : Math.min(count - 1, panel.acquisition.results.length)
        delegate: RowLayout {
            id: line
            spacing: Theme.space2
            required property int index
            readonly property var item: result?.row ?? panel.acquisition.batch[index]
            readonly property var result: index === panel.acquisition.retryIndex ? null : panel.acquisition.results[index]
            width: progress.width - Theme.space3
            height: Theme.controlHeight + Theme.space2
            Label {
                text: qsTr("第 %1 集  ").arg(line.item?.number ?? "") + (line.item?.name || line.item?.title || "")
                color: line.ListView.isCurrentItem ? Theme.accentFg : Theme.fgDefault
            }
            Label {
                Layout.fillWidth: false
                color: line.result?.error ? Theme.dangerFg : Theme.fgDefault
                text: line.result?.error ? qsTr("未加入") :
                      ({queued:qsTr("已加入队列"), matched:qsTr("已匹配"), review:qsTr("待核对"), timeout:qsTr("获取失败"),
                        skipped:qsTr("已跳过")})[line.result?.status] || (line.ListView.isCurrentItem
                            ? (panel.acquisition.paused ? qsTr("待接管") : panel.acquisition.running ? qsTr("获取中") : qsTr("已停止"))
                            : qsTr("待获取"))
            }
            Button {
                objectName: "review" + (line.item?.number ?? "")
                visible: panel.done && line.result?.status !== "queued"
                text: qsTr("核对")
                onClicked: panel.reviewIndex = line.index
            }
        }
    }
    Button {
        objectName: "submitEpisodes"
        Layout.fillWidth: true
        visible: panel.done && !panel.review
        enabled: panel.acquisition.ready.length > 0
        role: Button.Primary
        text: qsTr("加入 %1 集").arg(panel.acquisition.ready.length)
        onClicked: panel.submitRequested()
    }
    RowLayout {
        visible: !!panel.review
        spacing: Theme.space2
        Button {
            objectName: "reviewBack"
            text: qsTr("返回列表")
            onClicked: panel.reviewIndex = -1
        }
        Label {
            text: qsTr("第 %1 集").arg(panel.review?.row.number ?? "")
            font.weight: Theme.fontWeightSemibold
        }
        Button {
            objectName: "retryEpisode"
            text: qsTr("补取本集")
            onClicked: panel.acquisition.retry(panel.reviewIndex)
        }
    }
    TextField {
        objectName: "reviewTitle"
        visible: !!panel.review
        Layout.fillWidth: true
        Layout.minimumWidth: 0
        Accessible.name: qsTr("保存标题")
        text: panel.review?.row.name || ""
        placeholderText: panel.review?.row.title || qsTr("填写保存标题")
        onTextEdited: {
            panel.selection.editAvailableByNumber(panel.review.row.number, {name:text})
            panel.acquisition.rename(panel.reviewIndex, text)
        }
    }
    RowLayout {
        visible: !!panel.review?.match?.audioLanguages?.length
        spacing: Theme.space2
        Label { Layout.fillWidth: false; text: qsTr("音轨") }
        ComboBox {
            objectName: "reviewLanguage"
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            readonly property var languages: Array.from(panel.review?.match?.audioLanguages || [])
            model: [qsTr("跟随清单")].concat(languages.map(l => l.replace(/</g, "＜")))
            currentIndex: languages.indexOf(panel.review?.language) + 1
            onActivated: index => panel.acquisition.setLanguage(panel.reviewIndex, languages[index - 1] || "")
        }
    }
    Label {
        visible: !!panel.review
        wrapMode: Text.Wrap
        color: panel.review?.match && !panel.review.error ? Theme.fgMuted : Theme.dangerFg
        text: {
            const r = panel.review
            if (!r) return ""
            if (r.error) return r.error
            if (r.match)
                return r.manual ? qsTr("已手动选定") : r.match.protocol === "HLS"
                    ? qsTr("集号一致，唯一已加载清单与播放器时长相符")
                    : qsTr("集号一致，播放器地址与网页声明相符")
            return r.reason || (r.status === "timeout" ? qsTr("获取超时，请补取本集")
                : r.status === "skipped" ? qsTr("已跳过，请补取本集")
                : qsTr("无法唯一确认正片，请预览后选择，或播放正片再补取"))
        }
    }
    ListView {
        id: choices
        visible: !!panel.review
        Layout.fillWidth: true
        Layout.fillHeight: true
        clip: true
        model: panel.review?.candidates.length ?? 0
        C.ScrollBar.vertical: ScrollBar {}
        delegate: ColumnLayout {
            id: option
            required property int index
            readonly property var media: panel.review?.candidates[index] ?? ({})
            readonly property bool selected: !!media.url && panel.review?.match?.url === media.url
            readonly property var conflict: panel.acquisition.conflict(panel.reviewIndex, media.url)
            width: choices.width - Theme.space3
            spacing: Theme.space1
            Label {
                font.features: Theme.fontFeaturesTabular
                text: [qsTr("候选 %1").arg(option.index + 1), option.media.protocol,
                       option.media.duration > 0 ? qsTr("%1 秒").arg(Math.floor(option.media.duration)) : "",
                       option.media.domain].filter(Boolean).join(" · ")
            }
            Label {
                visible: !!text
                color: Theme.dangerFg
                wrapMode: Text.Wrap
                text: option.media.restricted || (option.conflict
                      ? qsTr("与第 %1 集使用同一媒体，不能重复采用").arg(option.conflict) : "")
            }
            RowLayout {
                spacing: Theme.space2
                Button {
                    objectName: "episodePreview" + option.index
                    text: qsTr("预览")
                    enabled: !option.media.restricted
                    onClicked: panel.previewRequested(option.media)
                }
                Button {
                    objectName: "chooseCandidate" + option.index
                    enabled: !option.media.restricted && !option.conflict
                    text: panel.acquisition.queuedUrls.includes(option.media.url) ? qsTr("关联已入队项")
                        : option.selected ? qsTr("取消采用") : qsTr("采用此项")
                    role: option.selected ? Button.Default : Button.Primary
                    onClicked: {
                        if (option.selected)
                            panel.acquisition.unchoose(panel.reviewIndex)
                        else
                            panel.acquisition.choose(panel.reviewIndex, option.media.url)
                    }
                }
                Label { text: option.selected ? qsTr("已采用") : ""; color: Theme.accentFg }
            }
            Item { Layout.preferredHeight: Theme.space2 }
        }
    }
    ListView {
        id: list
        visible: !panel.acquisition.active
        Layout.fillWidth: true
        Layout.fillHeight: true
        clip: true
        model: panel.selection.rows.length
        C.ScrollBar.vertical: ScrollBar {}
        delegate: RowLayout {
            id: entry
            spacing: Theme.space2
            required property int index
            readonly property var row: panel.selection.rows[index] ?? ({})
            width: list.width - Theme.space3
            height: Theme.controlHeight + Theme.space3
            function focusEpisode() { mark.forceActiveFocus() }
            CheckBox {
                id: mark
                objectName: "episode" + entry.row.number
                text: qsTr("第 %1 集").arg(entry.row.number)
                enabled: !entry.row.unavailable
                checked: !!entry.row.checked
                onClicked: panel.selection.edit(entry.index, {checked})
                onActiveFocusChanged: if (activeFocus) list.positionViewAtIndex(entry.index, ListView.Contain)
                Keys.onDownPressed: list.moveFocus(entry.index + 1)
                Keys.onUpPressed: list.moveFocus(entry.index - 1)
            }
            TextField {
                objectName: "episodeName" + entry.row.number
                visible: !entry.row.unavailable
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                text: entry.row.name || ""
                placeholderText: entry.row.title || qsTr("填写标题")
                Accessible.name: qsTr("第 %1 集标题").arg(entry.row.number)
                onTextEdited: panel.selection.edit(entry.index, {name: text})
                onActiveFocusChanged: if (activeFocus) list.positionViewAtIndex(entry.index, ListView.Contain)
            }
            Label {
                visible: !!entry.row.unavailable
                text: entry.row.conflict ? qsTr("目标冲突")
                    : [qsTr("未对应"), entry.row.name || entry.row.title].filter(Boolean).join(" · ")
                color: Theme.dangerFg
            }
            Button {
                visible: !!entry.row.unavailable && !entry.row.conflict
                text: qsTr("移除")
                onClicked: panel.selection.removeUnmatched(entry.index)
            }
        }
        function moveFocus(index) {
            if (index < 0 || index >= count)
                return
            currentIndex = index
            currentItem?.focusEpisode()
        }
    }
}

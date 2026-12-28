pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic as C
import OctoGrab.UI

ColumnLayout {
    id: panel
    required property EpisodeSelection selection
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
            text: panel.selection.group?.show || qsTr("剧名未知")
        }
        Button { objectName: "refreshEpisodes"; text: qsTr("重新识别"); onClicked: panel.refresh() }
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
        visible: count > 0
        Accessible.name: qsTr("选择季和线路")
        // 下拉控件内部使用自动文本格式，网页标签不传入标记字符。
        model: panel.selection.groups.map(g => (g.stale ? qsTr("未对应 · ") : "")
               + g.site + " · " + g.label.replace(/</g, "＜"))
        currentIndex: panel.selection.current
        onActivated: index => panel.selection.current = index
    }
    RowLayout {
        spacing: Theme.space2
        visible: panel.selection.available.length > 0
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
        visible: panel.selection.rows.length > 0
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
        visible: text.length > 0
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
    ListView {
        id: list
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
                text: entry.row.conflict ? qsTr("目标冲突") : qsTr("未对应 · ") + (entry.row.name || entry.row.title || "")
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

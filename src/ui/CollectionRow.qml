import QtQuick

// 合集实体行（v0.6 票 06，ui.md「合集实体行」契约）：封面 + 合集标题 + 库条目计数。
// 点击进合集详情。领域数据一律以属性传进来，组件不认识模型也不认识后端（照 EntryRow 先例）。
// 行高与缩略图沿用条目行基准（64 / 96×54），合集行没有勾选框，缩略图自左 space4 起。
Item {
    id: row

    property string title
    property int count
    property url coverSource
    signal opened()

    readonly property bool hovered: hoverHandler.hovered

    implicitHeight: Theme.entryRowHeight
    height: Theme.entryRowHeight

    // 悬停底色与行分隔线照条目行同一套令牌（ui.md 条目行的密度）。
    Rectangle {
        anchors.fill: parent
        color: Theme.rowHover
        opacity: row.hovered ? 1 : 0

        Behavior on opacity {
            NumberAnimation { duration: Theme.durationFast; easing.bezierCurve: Theme.easingBezier }
        }
    }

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

    Thumbnail {
        id: cover

        anchors.left: parent.left
        anchors.leftMargin: Theme.space4
        anchors.verticalCenter: parent.verticalCenter
        source: row.coverSource
    }

    Text {
        id: titleLabel

        anchors.left: cover.right
        anchors.leftMargin: Theme.space3
        anchors.right: countLabel.left
        anchors.rightMargin: Theme.space3
        anchors.verticalCenter: parent.verticalCenter
        text: row.title
        color: Theme.fgDefault
        font.pixelSize: Theme.fontSizeBody
        font.weight: Theme.fontWeightRegular
        font.contextFontMerging: true
        lineHeightMode: Text.FixedHeight
        lineHeight: Theme.lineHeightBody
        elide: Text.ElideRight
    }

    Text {
        id: countLabel

        anchors.right: parent.right
        anchors.rightMargin: Theme.space4
        anchors.verticalCenter: parent.verticalCenter
        text: qsTr("%1 条").arg(row.count)
        color: Theme.fgMuted
        font.pixelSize: Theme.fontSizeMeta
        font.weight: Theme.fontWeightRegular
        font.contextFontMerging: true
        font.features: Theme.fontFeaturesTabular
        lineHeightMode: Text.FixedHeight
        lineHeight: Theme.lineHeightMeta
    }

    // 键盘路径：Tab 聚焦、Enter/空格进详情（鼠标捷径之外兜一条键盘路，照行内操作先例）。
    activeFocusOnTab: true
    Keys.onReturnPressed: row.opened()
    Keys.onEnterPressed: row.opened()
    Keys.onSpacePressed: row.opened()

    FocusRing {
        anchors.fill: parent
        visible: row.activeFocus
    }

    MouseArea {
        anchors.fill: parent
        cursorShape: Qt.PointingHandCursor
        onClicked: {
            row.forceActiveFocus()
            row.opened()
        }
    }
}
import QtQuick

// 合集封面卡片（v0.6 票 07，ui.md「合集封面网格」契约）：16:9 封面 + 合集标题 + 库条目计数，
// 点击进合集详情，与实体行同一导航；封面来源与骨架占位政策与实体行一致（复用 Thumbnail）。
// 领域数据一律以属性传进来，组件不认识模型也不认识后端（照 CollectionRow 先例）。
Item {
    id: card

    property string title
    property int count
    property url coverSource
    signal opened()

    readonly property bool hovered: hoverHandler.hovered

    implicitWidth: Theme.collectionCardWidth
    implicitHeight: Theme.collectionCardHeight
    width: Theme.collectionCardWidth
    height: Theme.collectionCardHeight

    // 悬停底纹照实体行同一套令牌；只补间 opacity（ui.md 动效契约）。
    Rectangle {
        anchors.fill: parent
        radius: Theme.radiusMd
        color: Theme.rowHover
        opacity: card.hovered ? 1 : 0

        Behavior on opacity {
            NumberAnimation { duration: Theme.durationFast; easing.bezierCurve: Theme.easingBezier }
        }
    }

    HoverHandler {
        id: hoverHandler
    }

    Thumbnail {
        id: cover

        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        height: Theme.collectionCardCoverHeight
        source: card.coverSource
    }

    Text {
        id: titleLabel

        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: cover.bottom
        anchors.topMargin: Theme.space2
        text: card.title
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

        anchors.left: parent.left
        anchors.top: titleLabel.bottom
        anchors.topMargin: Theme.space1
        text: qsTr("%1 条").arg(card.count)
        color: Theme.fgMuted
        font.pixelSize: Theme.fontSizeMeta
        font.weight: Theme.fontWeightRegular
        font.contextFontMerging: true
        font.features: Theme.fontFeaturesTabular
        lineHeightMode: Text.FixedHeight
        lineHeight: Theme.lineHeightMeta
    }

    // 键盘路径：Tab 聚焦、Enter/空格进详情（照实体行先例）。
    activeFocusOnTab: true
    Keys.onReturnPressed: card.opened()
    Keys.onEnterPressed: card.opened()
    Keys.onSpacePressed: card.opened()

    FocusRing {
        anchors.fill: parent
        visible: card.activeFocus
    }

    MouseArea {
        anchors.fill: parent
        cursorShape: Qt.PointingHandCursor
        onClicked: {
            card.forceActiveFocus()
            card.opened()
        }
    }
}
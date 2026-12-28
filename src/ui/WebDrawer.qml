import QtQuick

// 面板和原生网页一起平移。收起保留 Loader，结束会话才在退场后卸载。
Item {
    id: drawer

    property alias panel: loader.sourceComponent
    readonly property alias item: loader.item
    property bool fullScreen: false
    property bool opened: false
    property string notice
    property real reveal: opened ? 1 : 0
    readonly property bool showing: opened || reveal > 0
    signal openRequested()

    function expand() {
        loader.active = true
        opened = true
    }

    function fold() {
        opened = false
        toggle.forceActiveFocus()
    }

    function endSession() {
        loader.ending = true
        fold()
    }

    Behavior on reveal {
        NumberAnimation {
            duration: drawer.opened ? Theme.durationSlow : Theme.durationBase
            // Qt 的单段曲线还需要终点，主题中存放的是两个控制点。
            easing.type: Easing.BezierSpline
            easing.bezierCurve: Theme.easingBezier.concat([1, 1])
        }
    }

    Rectangle {
        anchors.fill: parent
        visible: drawer.showing
        color: Theme.overlayBackdrop
        opacity: 0.45 * drawer.reveal
        MouseArea {
            anchors.fill: parent
            anchors.rightMargin: loader.width
            onClicked: drawer.fold()
        }
    }

    Loader {
        id: loader
        property bool ending: false
        anchors.right: parent.right
        height: parent.height
        width: drawer.fullScreen ? parent.width
               : Math.min(parent.width, Math.max(920, Math.round(parent.width * 0.75)))
        active: false
        visible: drawer.showing
        focus: drawer.opened
        transform: Translate { x: Math.round((1 - drawer.reveal) * loader.width) }

        onVisibleChanged: {
            if (!visible && ending) {
                active = false
                ending = false
            }
        }

        Rectangle {
            anchors.right: parent.left
            height: parent.height
            width: Theme.borderWidth
            color: Theme.borderDefault
        }
    }

    // 退场时保留控件原色，阻止对正在移走的面板误操作，右上角仍可反向展开。
    MouseArea {
        anchors.fill: parent
        visible: drawer.showing && !drawer.opened
    }

    // 固定右上角的命中区，挡住滑过按钮下方的标题栏文字。
    Rectangle {
        anchors.right: parent.right
        width: Theme.space4 + Theme.hitAreaToolbar + Theme.space1
        height: Theme.hitAreaToolbar + 2 * Theme.space3 - Theme.borderWidth
        color: Theme.canvasSubtle
        visible: !drawer.fullScreen

        IconButton {
            id: toggle
            objectName: "webToggle"
            x: Theme.space1
            y: Theme.space3
            width: Theme.hitAreaToolbar
            height: Theme.hitAreaToolbar
            enabled: !loader.ending
            text: drawer.opened ? qsTr("收起网页视频嗅探") : drawer.notice || qsTr("网页视频嗅探")
            hint: text
            Accessible.name: text
            Accessible.checkable: true
            Accessible.checked: drawer.opened
            onClicked: drawer.opened ? drawer.fold() : drawer.openRequested()

            contentItem: Item {
                scale: toggle.pressAmount
                Rectangle {
                    anchors.right: parent.right
                    visible: !drawer.showing && !!drawer.notice
                    width: Theme.space2
                    height: width
                    radius: width / 2
                    color: Theme.accentFg
                }
                Rectangle {
                    anchors.fill: parent
                    radius: Theme.radiusMd
                    color: Theme.accentMuted
                    opacity: drawer.reveal
                }

                // 与设置图标同一视觉尺寸。箭头指向下一次操作的方向。
                Rectangle {
                    id: frame
                    anchors.centerIn: parent
                    width: Theme.fontSizeSection
                    height: width - 2
                    radius: 3
                    color: Theme.transparent
                    border.color: drawer.opened ? Theme.accentFg : toggle.glyphColor
                    Rectangle {
                        x: 11
                        y: 1
                        width: Theme.borderWidth
                        height: parent.height - 2
                        color: frame.border.color
                    }
                    Text {
                        width: 12
                        height: parent.height
                        text: Theme.iconChevronRight
                        font.family: Theme.fontFamilyIcon
                        font.pixelSize: 8
                        font.weight: Theme.fontWeightSemibold
                        color: frame.border.color
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                        transform: Scale { origin.x: 6; xScale: 2 * drawer.reveal - 1 }
                    }
                }
            }
        }
    }
}

import QtQuick
import OctoGrab.UI
import EpisodeProbe

Window {
    id: root
    property int starts: 0
    property string status: ""
    property bool takeover: false
    visible: true
    width: 1000
    height: 580
    color: Theme.canvasDefault
    title: "OctoGrab · v0.7 逐集获取验证"

    WebDrawer {
        id: drawer
        anchors.fill: parent
        objectName: "drawer"
        onOpenRequested: expand()
        panel: Rectangle {
            color: Theme.canvasDefault
            Button {
                id: start
                objectName: "start"
                x: Theme.space3
                y: Theme.space3
                text: "获取所选"
                enabled: !root.starts
                onClicked: root.starts++
            }
            Text {
                anchors.left: start.right
                anchors.leftMargin: Theme.space3
                anchors.verticalCenter: start.verticalCenter
                text: root.status
                color: Theme.fgDefault
                font.pixelSize: Theme.fontSizeBody
            }
            Button {
                objectName: "resume"
                anchors.right: parent.right
                anchors.rightMargin: Theme.hitAreaToolbar + 3 * Theme.space4
                anchors.verticalCenter: start.verticalCenter
                visible: root.takeover
                text: "已切到本集，继续"
                onClicked: root.takeover = false
            }
            WebVideoView {
                objectName: "browser"
                anchors.fill: parent
                anchors.topMargin: start.height + 2 * Theme.space3
            }
        }
        Component.onCompleted: expand()
    }

    Text {
        objectName: "summary"
        visible: !drawer.showing
        anchors.right: parent.right
        anchors.rightMargin: Theme.hitAreaToolbar + 3 * Theme.space4
        y: Theme.space4
        text: root.status
        color: Theme.fgDefault
        font.pixelSize: Theme.fontSizeBody
    }
}

import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T

Dialog {
    id: dialog
    required property var actions
    property string message
    property bool removing
    parent: T.Overlay.overlay
    anchors.centerIn: parent
    title: removing ? qsTr("移除失败任务？") : qsTr("取消下载？")
    onAccepted: actions.confirm(true)
    onRejected: actions.confirm(false)

    Connections {
        target: dialog.actions
        function onConfirmationRequested(action, message) {
            dialog.removing = action === "remove"
            dialog.message = message
            dialog.open()
        }
    }

    contentItem: ColumnLayout {
        spacing: Theme.space3
        Text {
            Layout.fillWidth: true
            text: dialog.message
            textFormat: Text.PlainText
            color: Theme.fgDefault
            font.pixelSize: Theme.fontSizeBody
            font.weight: Theme.fontWeightRegular
            font.contextFontMerging: true
            lineHeightMode: Text.FixedHeight
            lineHeight: Theme.lineHeightBody
            wrapMode: Text.Wrap
        }
        RowLayout {
            Layout.alignment: Qt.AlignRight
            spacing: Theme.space2
            Button {
                objectName: "keepTasks"
                text: qsTr("保留任务")
                onClicked: dialog.reject()
            }
            Button {
                objectName: "discardTasks"
                text: dialog.removing ? qsTr("移除任务") : qsTr("取消下载")
                role: Button.Danger
                onClicked: dialog.accept()
            }
        }
    }
}

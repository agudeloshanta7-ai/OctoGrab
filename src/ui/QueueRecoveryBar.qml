import QtQuick
import QtQuick.Layouts

RowLayout {
    id: bar
    required property var session
    signal viewRequested()
    readonly property int pending: session.queueSummary.awaitingConsent
    property bool dismissed: false
    property bool viewed: false
    visible: session.restoredCount > 0 && !dismissed && (!viewed || pending > 0)
    spacing: Theme.space3

    Text {
        Layout.fillWidth: true
        text: bar.pending
              ? qsTr("启动时找回 %1 个任务，其中 %2 个可继续。").arg(bar.session.restoredCount).arg(bar.pending)
              : qsTr("启动时找回 %1 个任务。").arg(bar.session.restoredCount)
        color: Theme.fgDefault
        font.pixelSize: Theme.fontSizeBody
        font.contextFontMerging: true
        lineHeightMode: Text.FixedHeight
        lineHeight: Theme.lineHeightBody
        wrapMode: Text.Wrap
    }
    Button {
        objectName: "viewQueue"
        text: qsTr("查看队列")
        onClicked: {
            bar.viewed = true
            bar.viewRequested()
        }
    }
    Button {
        objectName: "continueRestored"
        role: Button.Primary
        text: qsTr("继续下载")
        enabled: bar.pending > 0
        visible: enabled
        onClicked: {
            bar.dismissed = true
            bar.session.continueRestoredDownloads()
        }
    }
    Button {
        role: Button.Ghost
        text: qsTr("关闭提示")
        onClicked: bar.dismissed = true
    }
}

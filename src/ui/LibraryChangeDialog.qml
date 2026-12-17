import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T

Dialog {
    id: dialog
    required property var session
    property bool fromSettings: false
    property string destination

    parent: T.Overlay.overlay
    anchors.centerIn: parent
    title: qsTr("切换库目录？")

    function request(path) {
        if (!path || path === session.libraryDirectory)
            return
        if (!session.entries.queueCount) {
            session.setLibraryDirectory(path, fromSettings)
            return
        }
        destination = path
        open()
    }

    onAccepted: session.setLibraryDirectory(destination, fromSettings)

    contentItem: ColumnLayout {
        spacing: Theme.space3
        Text {
            Layout.fillWidth: true
            text: qsTr("切换后，尚未入库的任务完成时会保存到以下目录。已入库的文件仍留在原目录。")
            textFormat: Text.PlainText
            color: Theme.fgMuted
            font.pixelSize: Theme.fontSizeBody
            font.weight: Theme.fontWeightRegular
            font.contextFontMerging: true
            lineHeightMode: Text.FixedHeight
            lineHeight: Theme.lineHeightBody
            wrapMode: Text.Wrap
        }
        Text {
            Layout.fillWidth: true
            text: dialog.destination
            textFormat: Text.PlainText
            color: Theme.fgDefault
            font.family: Theme.fontFamilyMono
            font.pixelSize: Theme.fontSizeMeta
            font.weight: Theme.fontWeightRegular
            font.contextFontMerging: true
            lineHeightMode: Text.FixedHeight
            lineHeight: Theme.lineHeightMeta
            maximumLineCount: 4
            elide: Text.ElideRight
            wrapMode: Text.WrapAnywhere
        }
        RowLayout {
            Layout.alignment: Qt.AlignRight
            spacing: Theme.space2
            Button {
                text: qsTr("取消")
                onClicked: dialog.reject()
            }
            Button {
                objectName: "confirmLibraryChange"
                text: qsTr("切换目录")
                role: Button.Primary
                onClicked: dialog.accept()
            }
        }
    }
}

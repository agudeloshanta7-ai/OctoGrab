import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T

Dialog {
    id: dialog
    required property var session
    required property int chosen
    property int episodeCount: 0
    readonly property var summary: session.queueSummary
    property bool committed: false
    property bool saveFailed: false
    property bool offerTray: false
    property bool trayReady: false
    signal saved()
    signal backgroundRequested()

    parent: T.Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(implicitWidth, parent.width - Theme.space6)
    title: offerTray ? qsTr("关闭窗口后如何处理任务？") : qsTr("退出 OctoGrab？")
    closePolicy: T.Popup.CloseOnEscape
    onOpened: save.forceActiveFocus()

    // 窗口关闭和确认按钮共用这个入口。确认后再次收到关闭事件时直接放行。
    function requestClose(explicitExit = false) {
        if (committed)
            return true
        if (visible) {
            if (explicitExit)
                offerTray = false
            return false
        }
        saveFailed = false
        remember.checked = false
        offerTray = !explicitExit && (summary.running > 0 || summary.waiting > 0)
        trayReady = offerTray && session.ensureTray()
        if (trayReady && session.closeAction === "tray") {
            backgroundRequested()
            return false
        }
        if (!chosen && !episodeCount && (!offerTray || session.closeAction === "save") && trySave(false))
            return true
        open()
        return false
    }

    function trySave(force) {
        committed = session.saveAndShutdown(force)
        saveFailed = !committed
        return committed
    }

    function finish(force) {
        if (!committed && trySave(force)) {
            if (offerTray && remember.checked && !force)
                session.closeAction = "save"
            saved()
        }
    }

    contentItem: ColumnLayout {
        spacing: Theme.space3
        Text {
            objectName: "exitSummary"
            Layout.fillWidth: true
            text: {
                const s = dialog.summary
                const lines = []
                const count = s.running + s.waiting + s.paused + s.failed
                if (count) {
                    lines.push(qsTr("还有 %1 个未完成任务").arg(count))
                    lines.push(qsTr("进行中 %1 · 等待中 %2 · 已暂停 %3 · 失败 %4")
                               .arg(s.running).arg(s.waiting).arg(s.paused).arg(s.failed))
                }
                if (dialog.chosen)
                    lines.push(qsTr("网页嗅探还有 %1 项已选资源未提交，退出后将清空选择。").arg(dialog.chosen))
                if (dialog.episodeCount)
                    lines.push(qsTr("还有 %1 集未提交，退出后将清空选集。").arg(dialog.episodeCount))
                if (dialog.offerTray && !dialog.trayReady)
                    lines.push(qsTr("系统托盘不可用。请保持窗口打开或保存退出。"))
                if (dialog.saveFailed)
                    lines.push(qsTr("未能保存下载队列。请检查磁盘空间和写入权限后重试。直接退出可能丢失任务和进度。"))
                if (!lines.length)
                    return qsTr("队列已清空，可以退出。")
                return lines.join("\n")
            }
            color: dialog.saveFailed ? Theme.dangerFg : Theme.fgDefault
            font.pixelSize: Theme.fontSizeBody
            font.contextFontMerging: true
            lineHeightMode: Text.FixedHeight
            lineHeight: Theme.lineHeightBody
            wrapMode: Text.Wrap
        }
        CheckBox {
            id: remember
            objectName: "rememberExit"
            visible: dialog.offerTray
            text: qsTr("有任务时记住选择，可在设置中修改")
        }
        Button {
            objectName: "backgroundExit"
            Layout.fillWidth: true
            visible: dialog.offerTray
            enabled: dialog.trayReady
            text: qsTr("最小化到系统托盘，继续处理")
            onClicked: {
                dialog.trayReady = dialog.session.ensureTray()
                if (!dialog.trayReady)
                    return
                if (remember.checked)
                    dialog.session.closeAction = "tray"
                dialog.close()
                dialog.backgroundRequested()
            }
        }
        RowLayout {
            Layout.alignment: Qt.AlignRight
            spacing: Theme.space2
            Button {
                visible: dialog.saveFailed
                role: Button.Danger
                text: qsTr("直接退出")
                onClicked: dialog.finish(true)
            }
            Button {
                objectName: "cancelExit"
                text: qsTr("取消")
                onClicked: dialog.reject()
            }
            Button {
                id: save
                objectName: "saveExit"
                role: Button.Primary
                text: dialog.saveFailed ? qsTr("重试保存") : qsTr("保存队列并退出")
                onClicked: dialog.finish(false)
            }
        }
    }
}

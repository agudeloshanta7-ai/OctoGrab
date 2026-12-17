pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Templates as T

Item {
    id: queue
    required property var session
    readonly property var entries: session.entries
    signal recoveryRequested(string key)

    TabBar {
        id: filters
        width: parent.width
        anchors.top: parent.top
        anchors.topMargin: Theme.space1
        clip: true
        Component.onCompleted: currentIndex = queue.entries.queueFilter
        onCurrentIndexChanged: if (count === queue.entries.queueFilters.length)
                                   queue.entries.queueFilter = currentIndex
        Repeater {
            model: queue.entries.queueFilters
            TabButton {
                required property int index
                required property string modelData
                objectName: "queueFilter" + index
                text: modelData
            }
        }
    }

    ListView {
        id: list
        objectName: "queueList"
        anchors.top: filters.bottom
        anchors.topMargin: Theme.space1
        anchors.bottom: parent.bottom
        width: parent.width
        clip: true
        model: queue.entries
        T.ScrollBar.vertical: ScrollBar {}

        delegate: Loader {
            id: delegate
            required property int index
            required property var model
            width: list.width
            sourceComponent: model.groupHeader ? heading : task

            Component {
                id: heading
                Button {
                    id: sectionButton
                    objectName: "toggleSection"
                    role: Button.Ghost
                    height: Theme.controlHeight
                    text: delegate.model.title + "  " + delegate.model.sectionCount
                    onClicked: queue.entries.toggleGroup(delegate.index)
                    background: Rectangle {
                        color: sectionButton.hovered ? Theme.rowHover : Theme.canvasSubtle
                        FocusRing { anchors.fill: parent; visible: sectionButton.visualFocus }
                    }
                    contentItem: Row {
                        spacing: Theme.space2
                        Text {
                            height: parent.height
                            verticalAlignment: Text.AlignVCenter
                            font.family: Theme.fontFamilyIcon
                            font.pixelSize: Theme.fontSizeMeta
                            color: Theme.fgMuted
                            text: delegate.model.groupExpanded ? Theme.iconChevronDown : Theme.iconChevronRight
                        }
                        Text {
                            height: parent.height
                            verticalAlignment: Text.AlignVCenter
                            text: sectionButton.text
                            color: Theme.fgDefault
                            font.pixelSize: Theme.fontSizeBody
                            font.weight: Theme.fontWeightSemibold
                            font.contextFontMerging: true
                        }
                    }
                }
            }

            Component {
                id: task
                EntryRow {
                    queueMode: true
                    title: delegate.model.title
                    author: delegate.model.author
                    durationText: delegate.model.durationText
                    sizeText: delegate.model.sizeText
                    resolutionText: delegate.model.resolutionText
                    thumbnailSource: delegate.model.thumbnailUrl
                    platform: delegate.model.platform
                    formatText: delegate.model.formatText
                    downloadState: delegate.model.downloadState
                    progress: delegate.model.downloadProgress
                    speedText: delegate.model.speedText
                    remainingText: delegate.model.remainingText
                    backendName: delegate.model.backendName
                    failureReason: delegate.model.failureReason
                    pauseSupported: delegate.model.pauseSupported
                    restartOnResume: paused && queue.session.restartOnResume(delegate.index)
                    recoveryKey: failed ? queue.session.webRecoveryKey(delegate.index) : ""
                    onRecoveryClicked: key => queue.recoveryRequested(key)
                    onDownloadClicked: queue.session.download(delegate.index)
                    onPauseClicked: queue.session.pauseDownload(delegate.index)
                    onResumeClicked: queue.session.resumeDownload(delegate.index)
                    onCancelClicked: queue.session.cancelDownload(delegate.index)
                }
            }
        }
    }

    EmptyState {
        objectName: "queueEmpty"
        anchors.fill: list
        visible: !list.count
        title: queue.entries.queueCount ? qsTr("没有符合条件的任务") : qsTr("下载队列为空")
        hint: queue.entries.queueCount ? qsTr("切换任务状态或清空搜索框。") : qsTr("粘贴链接开始下载。")
    }
}

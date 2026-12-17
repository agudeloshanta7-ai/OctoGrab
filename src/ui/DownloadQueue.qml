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

        // 跨区和入库会刷新模型。正在检查队尾时跟住队尾，中间位置保留滚动距离。
        Connections {
            target: queue.entries
            property real offset: 0
            property bool followEnd: false
            property bool pending: false
            function onModelAboutToBeReset() {
                if (pending || list.atYBeginning)
                    return
                offset = list.contentY - list.originY
                followEnd = list.atYEnd
                pending = true
                Qt.callLater(restore)
            }
            function restore() {
                if (!pending)
                    return
                pending = false
                list.forceLayout()
                if (followEnd)
                    list.positionViewAtEnd()
                else {
                    list.contentY = list.originY + offset
                    list.returnToBounds()
                }
            }
            function onQueueFilterChanged() { pending = false }
        }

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
                    background: ControlSurface {
                        cornerRadius: 0
                        fill: Theme.canvasSubtle
                        fillHover: sectionButton.fillHover
                        fillActive: sectionButton.fillActive
                        edge: sectionButton.edgeColor
                        hovered: sectionButton.hovered
                        pressed: sectionButton.down
                        focused: sectionButton.visualFocus
                        scale: sectionButton.pressAmount
                    }
                    contentItem: Row {
                        scale: sectionButton.pressAmount
                        spacing: Theme.space2
                        Text {
                            height: parent.height
                            verticalAlignment: Text.AlignVCenter
                            font.family: Theme.fontFamilyIcon
                            font.pixelSize: Theme.fontSizeMeta
                            lineHeightMode: Text.FixedHeight
                            lineHeight: Theme.lineHeightMeta
                            color: Theme.fgMuted
                            text: delegate.model.groupExpanded ? Theme.iconChevronDown : Theme.iconChevronRight
                        }
                        Text {
                            height: parent.height
                            verticalAlignment: Text.AlignVCenter
                            text: sectionButton.text
                            color: Theme.fgDefault
                            font.pixelSize: Theme.fontSizeSection
                            lineHeightMode: Text.FixedHeight
                            lineHeight: Theme.lineHeightSection
                            font.features: Theme.fontFeaturesTabular
                            font.weight: Theme.fontWeightSemibold
                            font.contextFontMerging: true
                        }
                    }
                }
            }

            Component {
                id: task
                MainEntryRow {
                    queueMode: true
                    session: queue.session
                    model: delegate.model
                    index: delegate.index
                    onRecoveryClicked: key => queue.recoveryRequested(key)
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

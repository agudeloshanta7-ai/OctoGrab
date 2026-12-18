pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Templates as T

Item {
    id: queue
    required property var session
    readonly property var entries: session.entries
    property bool shortcutsEnabled: true
    readonly property int selected: entries.queueSelectedCount
    readonly property var counts: entries.queueCounts
    signal recoveryRequested(string key)

    Shortcut {
        sequence: "Ctrl+A"
        enabled: queue.visible && queue.shortcutsEnabled
        onActivated: queue.entries.setAllVisibleSelected(true)
    }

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

    component ActionButton: Button {
        required property string command
        required property string label
        readonly property int affected: queue.counts[command] ?? 0
        objectName: "bulk" + command.charAt(0).toUpperCase() + command.slice(1)
        text: label + " " + affected
        role: Button.Ghost
        horizontalPadding: Theme.space2
        enabled: affected > 0
        onClicked: queue.session.queueActions.request(command, "")
    }

    Flow {
        id: actions
        anchors.top: filters.bottom
        anchors.topMargin: Theme.space1
        x: Theme.space2
        width: parent.width - x * 2
        spacing: Theme.space1
        CheckBox {
            objectName: "selectQueue"
            text: queue.selected ? qsTr("已选 %1").arg(queue.selected) : qsTr("全选")
            checkState: queue.entries.queueAllSelected ? Qt.Checked
                        : queue.selected ? Qt.PartiallyChecked : Qt.Unchecked
            nextCheckState: () => checkState === Qt.Checked ? Qt.Unchecked : Qt.Checked
            onClicked: queue.entries.setAllVisibleSelected(checked)
        }
        ActionButton { command: "pause"; label: queue.selected ? qsTr("暂停") : qsTr("全部暂停") }
        ActionButton { command: "resume"; label: queue.selected ? qsTr("恢复") : qsTr("全部继续") }
        ActionButton { command: "retry"; label: queue.selected ? qsTr("重试") : qsTr("重试全部失败项") }
        ActionButton { command: "cancel"; label: qsTr("取消"); visible: queue.selected > 0 }
        ActionButton { command: "remove"; label: qsTr("移除"); visible: queue.selected > 0 }
    }

    ListView {
        id: list
        objectName: "queueList"
        anchors.top: actions.bottom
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
            function onQueueFilterChanged() {
                pending = false
                filters.currentIndex = queue.entries.queueFilter
            }
        }

        delegate: Loader {
            id: delegate
            required property int index
            required property var model
            readonly property string waitingKey: model?.downloadState === "queued" ? model.taskKey : ""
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

    // 从等待行的缩略图或标题拖到另一行。列表滚动或刷新时只传任务键。
    MouseArea {
        id: dragArea
        anchors.fill: list
        preventStealing: true
        property string sourceKey
        property real startY
        property bool moving: pressed && Math.abs(mouseY - startY) >= Qt.styleHints.startDragDistance
        property var destination: null
        cursorShape: moving ? Qt.ClosedHandCursor : Qt.ArrowCursor
        function at(x, y) {
            return list.itemAt(x + list.contentX, y + list.contentY)
        }
        function updateTarget() {
            const item = at(mouseX, mouseY)
            destination = item?.waitingKey && item.waitingKey !== sourceKey ? item : null
        }
        onPressed: mouse => {
            const item = at(mouse.x, mouse.y)
            if (!item?.waitingKey || mouse.x < Theme.space4 + Theme.hitAreaIcon + Theme.space2
                    || mouse.x > width - 240 || mouse.y + list.contentY - item.y > item.item.summaryHeight) {
                mouse.accepted = false
                return
            }
            startY = mouse.y
            sourceKey = item.waitingKey
        }
        onPositionChanged: if (pressed) updateTarget()
        onCanceled: destination = null
        onReleased: mouse => {
            const item = at(mouse.x, mouse.y)
            destination = null
            if (!item?.waitingKey)
                return
            if (item.waitingKey === sourceKey)
                queue.entries.selectQueueRow(item.index, !item.model.selected, !!(mouse.modifiers & Qt.ShiftModifier))
            else if (Math.abs(mouse.y - startY) >= Qt.styleHints.startDragDistance)
                queue.session.queueActions.move(sourceKey, item.waitingKey)
        }
        Timer {
            interval: 32
            repeat: true
            running: dragArea.moving && (dragArea.mouseY < Theme.space4
                                         || dragArea.mouseY > list.height - Theme.space4)
            onTriggered: {
                const step = dragArea.mouseY < Theme.space4 ? -Theme.space3 : Theme.space3
                list.contentY = Math.max(list.originY, Math.min(list.originY + list.contentHeight - list.height,
                                                               list.contentY + step))
                dragArea.updateTarget()
            }
        }
        Rectangle {
            visible: dragArea.moving && !!dragArea.destination
            width: parent.width
            height: Theme.borderWidth * 2
            color: Theme.accentEmphasis
            y: !visible ? 0 : dragArea.destination.y - list.contentY
               + (dragArea.mouseY > dragArea.startY ? dragArea.destination.height - height : 0)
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

import QtQuick
import QtTest
import OctoGrab.UI
import OctoGrab.Tests

TestCase {
    id: test
    name: "DownloadQueue"
    when: windowShown

    Component {
        id: fixture
        Window {
            id: host
            width: 640
            height: 540
            visible: true
            color: Theme.canvasDefault
            property QueueFixture entries: QueueFixture {}
            property int paused: -1
            property string retried
            property string settings
            function showSettingsCategory(category) { settings = category }
            function retryNow(key, deadline) { retried = key + "/" + deadline }
            property QtObject queueActions: QtObject {
                property string requested
                property string moved
                signal confirmationRequested(string action, string message)
                function confirm(accepted) { requested = accepted ? "yes" : "no" }
                function request(action, key) { requested = action + "/" + key }
                function move(key, destination) { moved = key + "/" + destination }
            }
            property string copied
            property string libraryDirectory: "D:/Videos/新库"
            property string opened
            function copyTaskText(text) { copied = text }
            function openLibraryDirectory() { opened = libraryDirectory }
            function setLibraryDirectory(path, fromSettings) { libraryDirectory = path }
            property alias change: change
            property alias discard: discard
            QueueDiscardDialog { id: discard; actions: host.queueActions }
            LibraryChangeDialog { id: change; session: host }
            property alias drawer: drawer
            function pauseDownload(index) { paused = index }
            function restartOnResume(index) { return false }
            property bool all: false
            DownloadQueue { anchors.fill: parent; session: host; visible: !host.all }
            ListView {
                id: allList
                objectName: "allList"
                anchors.fill: parent
                visible: host.all
                model: visible ? host.entries : null
                delegate: MainEntryRow { width: allList.width; session: host }
            }
            WebDrawer {
                id: drawer
                anchors.fill: parent
                panel: Rectangle { color: Theme.canvasSubtle }
            }
        }
    }

    function test_showAllFromStartupWhileAlreadyInQueue() {
        const host = createTemporaryObject(fixture, test)
        host.entries.populate(4)
        const failed = findChild(host.contentItem, "queueFilter4")
        tryVerify(() => failed.width > 0 && failed.x > 0)
        mouseClick(failed)
        compare(host.entries.queueFilter, 4)
        host.entries.queueFilter = 0
        verify(findChild(host.contentItem, "queueFilter0").checked)
        mouseClick(failed)
        compare(host.entries.queueFilter, 4)
        host.close()
    }

    function test_retryCountdown_data() {
        return [{tag: "queue", all: false}, {tag: "all", all: true}]
    }

    function test_retryCountdown(data) {
        failOnWarning(/.*(TypeError|ReferenceError|Unable to assign|Binding loop).*/)
        const host = createTemporaryObject(fixture, test, {all: data.all})
        host.entries.populate(4)
        const list = findChild(host.contentItem, data.all ? "allList" : "queueList")
        if (data.all)
            host.entries.showAll()
        else
            host.entries.queueFilter = 2
        host.entries.retryWait(30)
        tryCompare(list, "count", data.all ? 4 : 2)
        tryVerify(() => !!findChild(list, "retryNow"))
        const retry = findChild(list, "retryNow")
        verify(retry.visible && retry.enabled)
        const status = findChild(list, "retryStatus")
        verify(status.visible && status.text.includes("30 秒"))
        host.entries.retryWait(29)
        tryVerify(() => status.text.includes("29 秒"))
        mouseClick(retry)
        compare(host.retried, "YouTube\n0/1234567890123")
        mouseClick(findChild(list, "cancelRetry"))
        compare(host.queueActions.requested, "cancel/YouTube\n0")
        host.close()
    }

    function test_expiredLogin() {
        const host = createTemporaryObject(fixture, test)
        host.entries.loginExpired()
        tryVerify(() => !!findChild(host.contentItem, "loginSettings"))
        mouseClick(findChild(host.contentItem, "loginSettings"))
        compare(host.settings, "douyin")
        host.close()
    }

    function test_confirmDiscard() {
        const host = createTemporaryObject(fixture, test)
        host.queueActions.confirmationRequested("cancel", "将取消 2 项，预计释放 8 KB。")
        tryVerify(() => host.discard.opened)
        mouseClick(findChild(host.contentItem, "keepTasks"))
        tryCompare(host.queueActions, "requested", "no")
        tryVerify(() => !host.discard.visible)
        host.queueActions.confirmationRequested("remove", "将移除 1 项。")
        tryVerify(() => host.discard.opened)
        mouseClick(findChild(host.contentItem, "discardTasks"))
        tryCompare(host.queueActions, "requested", "yes")
        host.close()
    }

    function test_confirmDirectDownload() {
        const host = createTemporaryObject(fixture, test)
        host.queueActions.confirmationRequested("direct", "请核对整批下载。\nhttps://www.douyin.com/user/author")
        tryVerify(() => host.discard.opened)
        compare(host.discard.title, "重新执行抖音直投？")
        const submit = findChild(host.contentItem, "discardTasks")
        compare(submit.text, "确认执行")
        mouseClick(findChild(host.contentItem, "keepTasks"))
        tryCompare(host.queueActions, "requested", "no")
        tryVerify(() => !host.discard.visible)
        host.queueActions.confirmationRequested("direct", "请核对整批下载。")
        tryVerify(() => host.discard.opened)
        mouseClick(submit)
        tryCompare(host.queueActions, "requested", "yes")
        host.close()
    }

    function test_multiSelect() {
        failOnWarning(/.*(TypeError|ReferenceError|Unable to assign|Binding loop).*/)
        const host = createTemporaryObject(fixture, test)
        host.entries.populate(10)
        const list = findChild(host.contentItem, "queueList")
        host.entries.queueFilter = 2
        tryCompare(list, "count", 7)
        tryVerify(() => !!list.itemAtIndex(3))
        const pause = findChild(host.contentItem, "bulkPause")
        verify(!!pause)
        verify(pause.text.includes("全部暂停") && pause.text.includes("7"))
        const one = findChild(list.itemAtIndex(1), "selectTask")
        const three = findChild(list.itemAtIndex(3), "selectTask")
        mouseClick(one)
        mouseClick(three, 10, 10, Qt.LeftButton, Qt.ShiftModifier)
        compare(host.entries.queueSelectedCount, 3)
        verify(pause.text.includes("3"))
        mouseClick(pause)
        compare(host.queueActions.requested, "pause/")
        host.requestActivate()
        tryVerify(() => host.active)
        keyClick(Qt.Key_A, Qt.ControlModifier)
        tryCompare(host.entries, "queueSelectedCount", 6)
        mouseClick(findChild(host.contentItem, "selectQueue"))
        compare(host.entries.queueSelectedCount, 0)
        one.forceActiveFocus()
        keyClick(Qt.Key_Space)
        three.forceActiveFocus()
        keyClick(Qt.Key_Space, Qt.ShiftModifier)
        compare(host.entries.queueSelectedCount, 3)
        mouseDrag(list.itemAtIndex(1), 85, 35, 0, 152, Qt.LeftButton)
        tryCompare(host.queueActions, "moved", "YouTube\n4/YouTube\n6")
        for (const placement of ["First", "Last"]) {
            mouseClick(findChild(list.itemAtIndex(2), "taskMenuButton"))
            const move = findChild(host.contentItem, "move" + placement)
            tryVerify(() => move.visible && move.enabled)
            waitForRendering(move)
            mouseClick(move)
            tryCompare(host.queueActions, "moved", "YouTube\n5/" + placement.toLowerCase())
            tryVerify(() => !move.visible)
        }
        host.close()
    }

    function test_libraryChange() {
        const host = createTemporaryObject(fixture, test)
        host.change.request("D:/First")
        compare(host.libraryDirectory, "D:/First")
        host.entries.populate(10)
        host.change.request("D:/Second")
        tryVerify(() => host.change.opened)
        compare(host.libraryDirectory, "D:/First")
        host.change.reject()
        tryVerify(() => !host.change.visible)
        compare(host.libraryDirectory, "D:/First")
        host.change.request("D:/Third")
        tryVerify(() => host.change.opened)
        mouseClick(findChild(host.contentItem, "confirmLibraryChange"))
        compare(host.libraryDirectory, "D:/Third")
        host.close()
    }

    function test_details_data() {
        return [{tag: "queue", all: false}, {tag: "all", all: true}]
    }

    function test_details(data) {
        failOnWarning(/.*(TypeError|ReferenceError|Unable to assign|Binding loop).*/)
        const host = createTemporaryObject(fixture, test, {all: data.all})
        host.entries.populate(10)
        const list = findChild(host.contentItem, data.all ? "allList" : "queueList")
        if (data.all)
            host.entries.showAll()
        else
            host.entries.queueFilter = 4
        const index = data.all ? 3 : 1
        tryCompare(list, "count", data.all ? 10 : 2)
        tryVerify(() => !!list.itemAtIndex(index))
        const row = list.itemAtIndex(index)
        const collapsed = row.height
        const more = findChild(row, "taskMenuButton")
        verify(!!more)
        function choose(name) {
            mouseClick(more)
            const action = findChild(host.contentItem, name)
            verify(!!action, name)
            tryVerify(() => action.visible && action.enabled)
            waitForRendering(action)
            mouseClick(action)
            tryVerify(() => !action.visible)
        }
        choose("toggleDetails")
        tryVerify(() => row.height > collapsed)
        const path = findChild(row, "taskDestination")
        // 预计保存路径（v0.6 票 04）：相对库根的目录段 + 模板主名，不再显示库根绝对路径。
        verify(path.text.includes("纪录片工作室"))
        verify(path.text.includes("[3]"))
        verify(!path.text.includes(host.libraryDirectory))
        // 切「按作者」+ 纯 ID 模板：预计路径变成「作者段\ID」，目录段组装可见。
        host.entries.predictAuthorDirectory()
        tryVerify(() => path.text.includes("纪录片工作室") && path.text.endsWith("3"))
        choose("openDestination")
        compare(host.opened, host.libraryDirectory)
        choose("copySource")
        compare(host.copied, "https://example.test/watch?v=3")
        choose("copyFailure")
        verify(host.copied.includes("请登录后重试"))
        verify(!host.copied.includes("secret"))
        choose("toggleDetails")
        tryCompare(row, "height", collapsed)
        choose("removeFailed")
        compare(host.queueActions.requested, "remove/YouTube\n3")
        host.close()
    }

    function test_queue_data() {
        return [ { tag: "narrow", count: 10, width: 640 },
                 { tag: "medium", count: 100, width: 900 },
                 { tag: "large", count: 500, width: 1280 } ]
    }

    function test_queue(data) {
        failOnWarning(/.*(TypeError|ReferenceError|Unable to assign).*/)
        const host = createTemporaryObject(fixture, test, { width: data.width })
        verify(host)
        tryVerify(() => host.visible)
        const empty = findChild(host.contentItem, "queueEmpty")
        verify(empty.visible)
        host.entries.populate(data.count)
        const list = findChild(host.contentItem, "queueList")
        tryCompare(list, "count", data.count + 4)
        tryVerify(() => list.itemAtIndex(1) !== null)
        verify(!empty.visible)
        for (const scheme of [Qt.ColorScheme.Light, Qt.ColorScheme.Dark]) {
            Qt.styleHints.colorScheme = scheme
            tryCompare(Theme, "dark", scheme === Qt.ColorScheme.Dark)
            waitForRendering(list)
            const button = findChild(list.itemAtIndex(1), "pauseTask")
            verify(button.visible && button.width >= Theme.hitAreaIcon)
            mouseClick(button)
            compare(host.paused, 1)
        }
        mouseClick(findChild(list.itemAtIndex(0), "toggleSection"))
        tryCompare(list, "count", data.count + 2)
        mouseClick(findChild(host.contentItem, "queueFilter4"))
        tryCompare(list, "count", 2)
        tryVerify(() => list.itemAtIndex(1) && !!findChild(list.itemAtIndex(1), "backendChoice"))
        verify(findChild(list.itemAtIndex(1), "backendChoice").visible)
        host.drawer.expand()
        tryCompare(host.drawer, "reveal", 1)
        host.drawer.fold()
        tryCompare(host.drawer, "reveal", 0)
        compare(list.count, 2)
        mouseClick(findChild(host.contentItem, "queueFilter0"))
        tryCompare(list, "count", data.count + 2)
        list.positionViewAtEnd()
        tryVerify(() => list.itemAtIndex(list.count - 1) !== null)
        host.entries.dispatchNext()
        waitForRendering(list)
        tryVerify(() => list.atYEnd)
        host.close()
    }

    function cleanup() { Qt.styleHints.colorScheme = Qt.ColorScheme.Unknown }
}

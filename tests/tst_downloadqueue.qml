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
            property alias drawer: drawer
            function pauseDownload(index) { paused = index }
            function restartOnResume(index) { return false }
            function webRecoveryKey(index) { return "" }
            DownloadQueue { anchors.fill: parent; session: host }
            WebDrawer {
                id: drawer
                anchors.fill: parent
                panel: Rectangle { color: Theme.canvasSubtle }
            }
        }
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

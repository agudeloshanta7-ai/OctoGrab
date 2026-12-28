import QtQuick
import QtTest
import OctoGrab.UI

TestCase {
    id: test
    name: "QueueExit"
    when: windowShown

    Component {
        id: fixture
        Window {
            id: host
            width: 640
            height: 480
            visible: true
            property var queueSummary: ({running: 1, waiting: 2, paused: 3, failed: 4, awaitingConsent: 0})
            property int chosen: 2
            property int saves: 0
            property bool writable: true
            property bool trayAvailable: true
            property string closeAction: "ask"
            property int backgrounds: 0
            function ensureTray() { return trayAvailable }
            function saveAndShutdown(force) {
                ++saves
                return writable || force
            }
            onClosing: event => event.accepted = prompt.requestClose()
            property alias prompt: prompt
            QueueExitDialog {
                id: prompt
                session: host
                chosen: host.chosen
                onBackgroundRequested: ++host.backgrounds
                onSaved: host.close()
            }
        }
    }

    Component {
        id: recovery
        Window {
            id: window
            width: 580
            height: 160
            visible: true
            property int restoredCount: 4
            property int queueCount: 4
            property var queueSummary: ({awaitingConsent: 2})
            property int continued: 0
            property bool viewed: false
            function continueRestoredDownloads() { ++continued }
            property alias banner: banner
            QueueRecoveryBar {
                id: banner
                width: parent.width
                session: window
                queueCount: window.queueCount
                onViewRequested: window.viewed = true
            }
        }
    }

    function test_startup() {
        const empty = createTemporaryObject(recovery, test, {restoredCount: 0})
        verify(!empty.banner.visible)
        empty.close()
        const completed = createTemporaryObject(recovery, test, {queueCount: 0})
        verify(!completed.banner.visible)
        completed.queueCount = 1
        verify(!completed.banner.visible)
        completed.close()
        const host = createTemporaryObject(recovery, test)
        const resume = findChild(host.banner, "continueRestored")
        tryVerify(() => resume.visible && resume.enabled)
        mouseClick(findChild(host.banner, "viewQueue"))
        verify(host.viewed && resume.visible)
        compare(host.continued, 0)
        mouseClick(resume)
        compare(host.continued, 1)
        verify(!host.banner.visible)
        host.close()
        const paused = createTemporaryObject(recovery, test, {queueSummary: {awaitingConsent: 0}})
        verify(!findChild(paused.banner, "continueRestored").enabled)
        mouseClick(findChild(paused.banner, "viewQueue"))
        verify(paused.viewed)
        compare(paused.continued, 0)
        verify(!paused.banner.visible)
        paused.close()
    }

    function test_rememberTrayAndExplicitExit() {
        const host = createTemporaryObject(fixture, test)
        host.close()
        tryCompare(host.prompt, "opened", true)
        verify(findChild(host.prompt, "saveExit").activeFocus)
        mouseClick(findChild(host.prompt, "rememberExit"))
        mouseClick(findChild(host.prompt, "cancelExit"))
        tryCompare(host.prompt, "visible", false)
        compare(host.closeAction, "ask")
        host.close()
        tryCompare(host.prompt, "opened", true)
        verify(!findChild(host.prompt, "rememberExit").checked)
        mouseClick(findChild(host.prompt, "rememberExit"))
        mouseClick(findChild(host.prompt, "backgroundExit"))
        tryCompare(host.prompt, "visible", false)
        compare(host.closeAction, "tray")
        host.close()
        compare(host.backgrounds, 2)
        compare(host.saves, 0)
        verify(!host.prompt.requestClose(true))
        tryCompare(host.prompt, "opened", true)
        verify(!findChild(host.prompt, "backgroundExit").visible)
        mouseClick(findChild(host.prompt, "cancelExit"))
        tryCompare(host.prompt, "visible", false)
        host.chosen = 0
        verify(host.prompt.requestClose(true))
        compare(host.saves, 1)
        host.close()
    }

    function test_unavailableTrayAndRememberSave() {
        const host = createTemporaryObject(fixture, test, {closeAction: "tray", trayAvailable: false})
        host.close()
        tryCompare(host.prompt, "opened", true)
        verify(!findChild(host.prompt, "backgroundExit").enabled)
        compare(host.backgrounds, 0)
        mouseClick(findChild(host.prompt, "rememberExit"))
        mouseClick(findChild(host.prompt, "saveExit"))
        tryCompare(host, "visible", false)
        compare(host.closeAction, "save")
        const next = createTemporaryObject(fixture, test, {closeAction: "save"})
        next.close()
        tryCompare(next.prompt, "opened", true)
        compare(next.saves, 0)
        mouseClick(findChild(next.prompt, "cancelExit"))
        tryCompare(next.prompt, "visible", false)
        next.chosen = 0
        next.close()
        tryCompare(next, "visible", false)
        compare(next.saves, 1)
    }

    function test_pausedAndFailedOnly() {
        const host = createTemporaryObject(fixture, test, {
            chosen: 0, queueSummary: {running: 0, waiting: 0, paused: 1, failed: 1, awaitingConsent: 0}
        })
        host.close()
        tryCompare(host, "visible", false)
        compare(host.saves, 1)
    }

    function test_episodesOnly() {
        const host = createTemporaryObject(fixture, test, {
            chosen: 0, queueSummary: {running: 0, waiting: 0, paused: 0, failed: 0, awaitingConsent: 0}
        })
        host.prompt.episodeCount = 9
        verify(!host.prompt.requestClose(true))
        verify(findChild(host.prompt, "exitSummary").text.includes("9 集"))
        compare(host.saves, 0)
        host.prompt.reject()
    }

    function test_chosenOnlyAndSaveError() {
        const host = createTemporaryObject(fixture, test, {
            writable: false, queueSummary: {running: 0, waiting: 0, paused: 0, failed: 0, awaitingConsent: 0}
        })
        host.close()
        tryCompare(host.prompt, "opened", true)
        compare(host.saves, 0)
        mouseClick(findChild(host.prompt, "saveExit"))
        verify(host.visible)
        verify(findChild(host.prompt, "exitSummary").text.includes("未能保存"))
        host.close()
        compare(host.saves, 1)
        mouseClick(findChild(host.prompt, "cancelExit"))
        tryCompare(host.prompt, "visible", false)
        verify(host.visible)
        host.writable = true
        host.close()
        tryCompare(host.prompt, "opened", true)
        mouseClick(findChild(host.prompt, "saveExit"))
        tryCompare(host, "visible", false)
        compare(host.saves, 2)
    }

    function test_repeatCancelAndSave() {
        const host = createTemporaryObject(fixture, test)
        host.close()
        host.close()
        tryCompare(host.prompt, "opened", true)
        const summary = findChild(host.prompt, "exitSummary")
        verify(summary.text.includes("进行中 1") && summary.text.includes("等待中 2"))
        verify(summary.text.includes("已暂停 3") && summary.text.includes("失败 4"))
        verify(summary.text.includes("2 项已选"))
        mouseClick(findChild(host.prompt, "cancelExit"))
        tryCompare(host.prompt, "visible", false)
        verify(host.visible)
        compare(host.saves, 0)
        host.close()
        tryCompare(host.prompt, "opened", true)
        mouseClick(findChild(host.prompt, "saveExit"))
        tryCompare(host, "visible", false)
        compare(host.saves, 1)
    }
}

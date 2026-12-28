import QtQuick
import QtTest
import OctoGrab.UI
import "../../src/app" as App

TestCase {
    name: "WebSelection"
    when: windowShown

    Component {
        id: fixture
        Window {
            id: host
            visible: true
            height: 640
            property alias pane: pane
            property string webProxyUrl: ""
            property var mediaTypeLabels: ["视频"]
            property var qualityTierLabels: ["最佳"]
            property var formatContainerLabels: ["MP4"]
            property var formatCodecLabels: ["默认"]
            property var formatAudioLabels: ["默认"]
            property int mediaTypeIndex: 0
            property int qualityTierIndex: 0
            property int formatContainerIndex: 0
            property int formatCodecIndex: 0
            property int formatAudioIndex: 0
            property int downloads: 0
            function downloadWebVideo() { ++downloads; return "" }
            App.WebVideoPane {
                id: pane
                anchors.fill: parent
                session: host
                exitPromptVisible: false
            }
        }
    }

    function test_selection_data() {
        return [{tag:"linked", width:1100}, {tag:"same", width:620}]
    }

    function test_selection(data) {
        Qt.styleHints.colorScheme = data.width < 750 ? Qt.ColorScheme.Dark : Qt.ColorScheme.Light
        const host = createTemporaryObject(fixture, this, {width: data.width})
        const pane = host.pane
        pane.present(site.url + data.tag, "")
        tryVerify(() => site.loaded === data.tag, 10000)
        if (pane.compact)
            findChild(pane, "togglePanel").click()
        const tab = findChild(pane, "episodesTab")
        tab.forceActiveFocus()
        keyClick(Qt.Key_Space)
        const model = pane.episodes
        tryVerify(() => model.available.length === 5, 5000)
        compare(model.group.show, "海边的一天")
        compare(model.selected.length, 0)
        compare(!!model.rows[0].href, data.tag === "linked")
        const first = findChild(pane, "firstEpisode")
        first.forceActiveFocus()
        keyClick(Qt.Key_1)
        keyClick(Qt.Key_Tab)
        keyClick(Qt.Key_1)
        keyClick(Qt.Key_0)
        keyClick(Qt.Key_Return)
        compare(model.selected.length, 5)
        verify(model.feedback.includes("6–10"))
        const title = findChild(pane, "episodeName1")
        title.forceActiveFocus()
        keyClick(Qt.Key_X)
        site.expand()
        tryCompare(site, "loaded", "expanded")
        findChild(pane, "refreshEpisodes").click()
        tryVerify(() => model.available.length === 10)
        compare(model.selected.length, 5)
        compare(model.selected[0].name, "x")
        findChild(pane, "lastEpisode").forceActiveFocus()
        keyClick(Qt.Key_Return)
        compare(model.selected.length, 10)
        const third = findChild(pane, "episode3")
        third.forceActiveFocus()
        verify(third.activeFocus)
        verify(third.checked)
        keyClick(Qt.Key_Space)
        verify(!third.checked)
        compare(model.selected.map(r => r.number), [1,2,4,5,6,7,8,9,10])
        compare(pane.pending, 9)
        const chooser = findChild(pane, "episodeGroup")
        compare(chooser.count, 2)
        chooser.forceActiveFocus()
        keyClick(Qt.Key_Down)
        compare(model.current, 1)
        compare(model.rows[0].title, "重逢")
        model.selectAll(true)
        compare(chooser.currentIndex, 1)
        compare(pane.pending, 10)
        model.selectAll(false)
        keyClick(Qt.Key_Up)
        compare(model.selected.length, 9)
        if (pane.compact) {
            findChild(pane, "togglePanel").click()
            verify(!pane.showResources)
            findChild(pane, "togglePanel").click()
        }
        compare(pane.pending, 9)
        pane.discover({source:"https://example.org",url:"https://example.org/movie.mp4"})
        pane.change(0, {checked:true, name:"手选标题"})
        pane.visit(site.url + "empty")
        tryCompare(site, "loaded", "empty")
        tab.click()
        tryCompare(model, "recognized", false)
        compare(pane.pending, 10)
        findChild(pane, "resourcesTab").click()
        compare(pane.rows[0].name, "手选标题")
        compare(pane.chosen, 1)
        pane.change(0, {checked:false})
        pane.requestClose()
        tryCompare(findChild(pane, "confirmEnd"), "visible", true)
        compare(host.downloads, 0)
        compare(site.actions, 0)
        pane.shutdown()
    }

    function test_returnAfterStop() {
        const host = createTemporaryObject(fixture, this, {width:1100})
        const pane = host.pane
        pane.present(site.url + "buttons", "")
        tryCompare(site, "loaded", "buttons", 8000)
        findChild(pane, "episodesTab").click()
        tryVerify(() => pane.episodes.available.length === 4)
        pane.episodes.edit(0, {checked:true})
        findChild(pane, "acquireEpisodes").click()
        const a = pane.acquisition
        tryCompare(site, "loaded", "changed")
        pane.visit(site.url + "empty")
        tryCompare(site, "loaded", "empty")
        a.stop()
        a.resume()
        tryCompare(a, "paused", true)
        pane.visit(site.url + "buttons#other")
        tryCompare(site, "loaded", "other")
        findChild(pane, "resumeEpisodes").click()
        tryCompare(a, "paused", true, 3000)
        compare(a.results.length, 0)
        pane.visit(site.url + "empty")
        tryCompare(site, "loaded", "empty")
        pane.visit(site.url + "buttons#manual")
        tryCompare(site, "loaded", "manual")
        findChild(pane, "resumeEpisodes").click()
        tryCompare(a, "state", "done", 15000)
        compare(a.results[0].status, "timeout")
        compare(site.actions, 0)
        pane.shutdown()
    }

    function test_changedButtons() {
        const host = createTemporaryObject(fixture, this, {width:1100})
        const pane = host.pane
        pane.present(site.url + "buttons", "")
        tryCompare(site, "loaded", "buttons", 8000)
        findChild(pane, "episodesTab").click()
        tryVerify(() => pane.episodes.available.length === 4)
        pane.episodes.selectAll(true)
        findChild(pane, "acquireEpisodes").click()
        const a = pane.acquisition
        tryCompare(site, "loaded", "changed")
        a.timeout(a.token)
        for (const n of [1,2,4,5]) {
            tryCompare(a, "paused", true)
            compare(a.target.number, n)
            a.skip()
        }
        compare(a.state, "done")
        compare(site.actions, 0)
        pane.shutdown()
    }

    function test_navigation() {
        const host = createTemporaryObject(fixture, this, {width:1100})
        const pane = host.pane
        pane.present(site.url + "guard", "")
        tryCompare(site, "loaded", "guard", 8000)
        findChild(pane, "episodesTab").click()
        tryVerify(() => pane.episodes.available.length === 4)
        pane.episodes.selectAll(true)
        findChild(pane, "acquireEpisodes").click()
        const a = pane.acquisition
        tryCompare(site, "loaded", "empty")
        tryCompare(a, "paused", true)
        compare(a.target.number, 1)
        a.skip()
        tryCompare(site, "loaded", "login")
        tryCompare(a, "paused", true)
        compare(a.target.number, 2)
        a.skip()
        tryCompare(site, "loaded", "empty")
        compare(a.state, "running")
        pane.visit(site.url + "guard")
        tryCompare(site, "loaded", "guard")
        compare(a.state, "paused")
        compare(a.target.number, 4)
        a.stop()
        a.resume()
        tryCompare(site, "loaded", "empty")
        pane.requestClose()
        const prompt = findChild(pane, "confirmEnd")
        tryCompare(prompt, "visible", true)
        prompt.accept()
        compare(a.state, "idle")
        compare(a.results.length, 0)
        compare(pane.pending, 0)
        compare(site.actions, 0)
        compare(host.downloads, 0)
    }

    function cleanupTestCase() {
        Qt.styleHints.colorScheme = Qt.ColorScheme.Unknown
        tryVerify(() => site.profilesReleased(), 8000)
    }
}

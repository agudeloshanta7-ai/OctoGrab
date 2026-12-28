import QtQuick
import QtTest
import OctoGrab.UI
import "../../src/app" as App

TestCase {
    name: "EpisodePages"
    when: windowShown
    readonly property var config: JSON.parse(linkedSite)

    Window {
        id: host
        width: 1200
        height: 700
        visible: true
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
        WebDrawer {
            id: drawer
            anchors.fill: parent
            notice: item?.acquisition.hint ?? ""
            onOpenRequested: { expand(); item.present("", "") }
            panel: App.WebVideoPane {
                session: host
                exitPromptVisible: false
                onFinished: drawer.endSession()
            }
        }
    }

    function test_fold() {
        drawer.expand()
        const pane = drawer.item
        pane.present(config.home, "")
        tryVerify(() => {
            findChild(pane, "episodesTab").click()
            return pane.episodes.available.length === 10
        }, 8000)
        pane.episodes.selectAll(true)
        pane.episodes.edit(2, {checked:false})
        const toggle = findChild(drawer, "webToggle")
        if (config.current)
            tryVerify(() => pane.rows.some(r => r.media.url === config.urls[0]))
        findChild(pane, "acquireEpisodes").click()
        const a = pane.acquisition
        tryVerify(() => a.target?.number === 2, 16000)
        toggle.click()
        tryCompare(drawer, "showing", false)
        if (config.gate) {
            tryCompare(a, "paused", true, 20000)
            compare(a.target.number, 4)
            compare(a.results.length, 2)
            verify(toggle.text.includes("待接管"))
            verify(toggle.activeFocus)
            toggle.click()
            tryVerify(() => pane.visible && pane.selecting)
            findChild(pane, "resumeEpisodes").click()
            toggle.click()
        }
        tryVerify(() => a.paused || a.state === "done", 75000)
        compare(a.state, "done")
        verify(toggle.text.includes("待确认"))
        verify(toggle.activeFocus)
        compare(a.results.map(r => r.match?.url ?? ""), config.urls)
        for (let i = 0; i < config.urls.length; ++i)
            compare(a.results[i].status, config.urls[i] ? "matched" : "review")
        if (!config.urls[5])
            compare(a.results[5].candidates.length, 2)
        compare(a.results[1].match.heights.length, 2)
        compare(a.results[1].match.audioLanguages, ["zh"])
        verify(!a.results[1].candidates.some(c => c.url.endsWith("/audio.m3u8")))
        compare(host.downloads, 0)
        compare(host.qualityTierIndex, 0)
        toggle.click()
        compare(pane.pending, 9)
        pane.requestClose()
        const prompt = findChild(pane, "confirmEnd")
        tryCompare(prompt, "visible", true)
        prompt.accept()
        tryCompare(drawer, "item", null)
        tryVerify(() => site.profilesReleased(), 8000)
    }
}

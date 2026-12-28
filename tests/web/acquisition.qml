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
        property var qualityTierLabels: ["最佳", "720p"]
        function previewTool() { return config.tool }
        function previewProxy() { return "" }
        property var formatContainerLabels: ["MP4"]
        property var formatCodecLabels: ["默认"]
        property var formatAudioLabels: ["默认"]
        property int mediaTypeIndex: 0
        property int qualityTierIndex: 0
        property int formatContainerIndex: 0
        property int formatCodecIndex: 0
        property int formatAudioIndex: 0
        property var tasks: []
        readonly property int downloads: tasks.length
        function downloadWebVideo(media, type, quality, container, codec, audio, language, key) {
            tasks = tasks.concat({url:media.url, title:media.title, quality, language, key,
                                  number:media.episodeNumber, show:media.show,
                                  season:media.seasonId, episode:media.episodeId})
            return ""
        }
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
        host.requestActivate()
        tryCompare(host, "active", true)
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
        verify(toggle.activeFocus, "active=" + host.active + ", focus=" + host.activeFocusItem + ", toggle=" + toggle.focus)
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
        if (config.current || config.case === "linked-fold" || config.case === "linked-submit") {
            const join = findChild(pane, "submitEpisodes")
            verify(!!join)
            const partial = config.case === "linked-submit"
            a.rename(1, "重逢")
            a.setLanguage(1, "zh")
            findChild(pane, "webQuality").currentIndex = 1
            const first = pane.rows.findIndex(r => r.media.url === config.urls[0])
            pane.change(first, {checked:true})
            pane.updateResource({url:"other", source:"other"})
            pane.change(pane.rows.length - 1, {checked:true})
            compare(join.text, partial ? "加入 8 集" : "加入 9 集")
            join.click()
            compare(host.tasks.map(t => t.url), config.urls.filter((_,i) => !partial || i !== 5))
            compare(host.tasks[1].title, "重逢")
            compare(host.tasks[2].number, 4)
            compare(host.tasks[2].season, "sea-s1")
            compare(host.tasks[2].episode, "sea-4")
            compare(host.tasks[2].show, "海边的一天")
            compare(host.tasks[1].language, "zh")
            compare(host.tasks[1].quality, 1)
            compare(pane.chosen, 1)
            compare(pane.episodes.pending, partial ? 1 : 0)
            verify(!!pane.submit(first))
            if (partial) {
                findChild(pane, "review7").click()
                findChild(pane, "retryEpisode").click()
                tryCompare(a, "state", "done", 16000)
                compare(join.text, "加入 1 集")
                join.click()
                compare(host.tasks[8].url, config.seven)
            }
            compare(host.downloads, 9)
            compare(pane.pending, 1)
            verify(!join.enabled)
        }
        if (config.case === "linked-review") {
            host.width = 620
            tryVerify(() => pane.compact && pane.panelWidth > 0)
            const count = findChild(pane, "reviewCount")
            verify(!!count)
            compare(count.text, "8 集可提交，1 集待处理")
            findChild(pane, "review2").click()
            const title = findChild(pane, "reviewTitle")
            title.text = "重逢"
            title.textEdited()
            findChild(pane, "reviewLanguage").activated(1)
            findChild(pane, "reviewBack").click()
            findChild(pane, "reviewOptions").click()
            const quality = findChild(pane, "webQuality")
            tryCompare(quality, "visible", true)
            quality.currentIndex = 1
            findChild(pane, "reviewOptions").click()
            findChild(pane, "review7").click()
            const i = a.results[5].candidates.findIndex(c => c.url === config.seven)
            verify(i >= 0)
            tryVerify(() => !!findChild(pane, "episodePreview" + i))
            findChild(pane, "episodePreview" + i).click()
            tryCompare(findChild(pane, "previewFrame"), "status", Image.Ready, 15000)
            findChild(pane, "closePreview").click()
            findChild(pane, "togglePanel").click()
            tryCompare(pane, "panelWidth", 0)
            findChild(pane, "togglePanel").click()
            tryCompare(findChild(pane, "retryEpisode"), "visible", true)
            findChild(pane, "chooseCandidate" + i).click()
            compare(a.ready[5].match.url, config.seven)
            findChild(pane, "retryEpisode").click()
            tryCompare(a, "state", "done", 16000)
            compare(count.text, "9 集可提交，0 集待处理")
            compare(a.ready[5].match.url, config.seven)
            compare(a.ready[1].row.name, "重逢")
            compare(a.ready[1].language, "zh")
            compare(pane.episodes.selected[1].name, "重逢")
            compare(quality.currentIndex, 1)
            compare(host.qualityTierIndex, 0)
            compare(host.downloads, 0)
            findChild(pane, "returnToSelection").click()
            const discard = findChild(pane, "discardReview")
            tryCompare(discard, "visible", true)
            discard.reject()
            compare(a.ready.length, 9)
            findChild(pane, "resourcesTab").click()
            findChild(pane, "clearCandidates").click()
            findChild(pane, "episodesTab").click()
            findChild(pane, "review7").click()
            const result = a.results[5]
            const selected = result.candidates.findIndex(c => c.url === config.seven)
            tryVerify(() => !!findChild(pane, "episodePreview" + selected))
            findChild(pane, "episodePreview" + selected).click()
            a.observe(result.attempt, {source:result.row.href, url:config.seven, restricted:"受限"})
            compare(findChild(pane, "previewStatus").text, "受限")
            compare(a.ready.length, 8)
            findChild(pane, "closePreview").click()
            verify(!findChild(pane, "chooseCandidate" + selected).enabled)
            findChild(pane, "reviewBack").click()
            findChild(pane, "returnToSelection").click()
            tryCompare(discard, "visible", true)
            discard.accept()
            compare(a.state, "idle")
            compare(pane.episodes.selected[1].name, "重逢")
        }
        pane.requestClose()
        const prompt = findChild(pane, "confirmEnd")
        tryCompare(prompt, "visible", true)
        prompt.accept()
        tryCompare(drawer, "item", null)
        tryVerify(() => site.profilesReleased(), 8000)
    }
}

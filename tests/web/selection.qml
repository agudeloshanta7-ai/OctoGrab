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
            function previewTool() { return linkedSite ? JSON.parse(linkedSite).tool : testExecutable }
            function previewProxy() { return webProxyUrl }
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
            property int revision: 1
            function webRecoveryInfo(key) {
                return {title:"重逢", show:"海边", episodeNumber:4, paused:true, revision:revision}
            }
            property var submitted
            function downloadWebVideo(media) { submitted = media; ++downloads; return "" }
            App.WebVideoPane {
                id: pane
                anchors.fill: parent
                session: host
                exitPromptVisible: false
            }
        }
    }

    function test_manualSubmissionUsesSamePageIdentityOnly() {
        const host = createTemporaryObject(fixture, this, {width:1100})
        const pane = host.pane
        const media = {source:site.url + "first", url:site.url + "video.mp4", protocol:"MP4"}
        pane.acquisition.results = [{row:{number:4, seasonId:"s1"}, match:media, status:"matched"}]
        pane.discover(Object.assign({}, media, {source:site.url + "other"}))
        pane.download(0)
        compare(host.downloads, 1)
        verify(!host.submitted.episodeNumber)
        verify(!host.submitted.seasonId)
    }

    function test_recoverOneEpisode() {
        const host = createTemporaryObject(fixture, this, {width:1100})
        const pane = host.pane
        const item = {source:site.url, url:site.url + "old.mp4", protocol:"MP4", title:"正片"}
        pane.discover(item)
        compare(pane.episodeLabel({episodeNumber:4}), "第 4 集")
        pane.change(0, {checked:true})
        pane.present("", "four")
        verify(pane.notice.includes("粘贴"))
        pane.batch()
        compare(host.downloads, 0)
        verify(!pane.available(pane.rows[0]))
        pane.discover(Object.assign({}, item, {episodeNumber:5, show:"海边"}))
        pane.download(0)
        verify(pane.notice.includes("第 5 集"))
        pane.discover(item)
        pane.download(0)
        const prompt = findChild(pane, "recoveryPrompt")
        verify(prompt.text.includes("海边") && prompt.text.includes("第 4 集"))
        verify(prompt.text.includes("人工核对"))
        findChild(pane, "rejectCandidate").click()
        compare(host.downloads, 0)
        tryCompare(findChild(pane, "candidateEditor"), "visible", false)
        pane.download(0)
        pane.discover(Object.assign({}, item, {episodeNumber:5}))
        findChild(pane, "acceptCandidate").click()
        compare(host.downloads, 0)
        verify(pane.notice.includes("变化"))
        tryCompare(findChild(pane, "candidateEditor"), "visible", false)
        pane.discover(item)
        pane.download(0)
        ++host.revision
        findChild(pane, "acceptCandidate").click()
        compare(host.downloads, 0)
        verify(pane.notice.includes("变化"))
        tryCompare(findChild(pane, "candidateEditor"), "visible", false)
        pane.present("", "four")
        pane.discover(item)
        pane.acquisition.results = [{row:{number:4, seasonId:"s2"}, match:item, status:"matched"}]
        pane.download(0)
        findChild(pane, "acceptCandidate").click()
        compare(host.downloads, 1, pane.notice)
        compare(host.submitted.seasonId, "s2")
        compare(pane.replaceKey, "")
    }

    function test_recoveryPlayback() {
        const host = createTemporaryObject(fixture, this, {width:1100})
        const pane = host.pane
        pane.present(site.url + "recovery", "four")
        tryVerify(() => pane.rows.length > 0, 8000)
        pane.download(0)
        verify(pane.notice.includes("第 5 集"), pane.notice)
        compare(host.downloads, 0)
        pane.shutdown()
    }

    function test_pauseForRecovery() {
        const host = createTemporaryObject(fixture, this, {width:1100})
        const pane = host.pane
        const run = pane.acquisition
        run.start(site.url, "选集", [{number:1}, {number:2}], "海边")
        const before = run.token
        pane.present("", "four")
        verify(run.paused)
        run.timeout(before)
        compare(run.target.number, 1)
        pane.present("", "")
        compare(pane.replaceKey, "four")
        findChild(pane, "cancelRecovery").click()
        findChild(pane, "episodesTab").click()
        findChild(pane, "resumeEpisodes").click()
        verify(run.token > before)
        compare(run.target.number, 1)
    }

    function test_cancelPreview() {
        const host = createTemporaryObject(fixture, this, {width: 1100})
        const pane = host.pane
        const slow = {source: site.url, url: site.url + "slow.mp4", protocol: "MP4"}
        pane.discover(slow)
        pane.discover({source: site.url, url: site.url + "other.mp4", protocol: "MP4", restricted: "受限"})
        tryVerify(() => !!findChild(pane, "preview1"))
        for (const action of ["preview1", "closePreview", "refresh", "clearCandidates", "end"]) {
            pane.discover(slow)
            tryVerify(() => !!findChild(pane, "preview0"))
            findChild(pane, "preview0").click()
            tryCompare(site, "sampling", 1)
            if (action === "end")
                pane.shutdown()
            else if (action === "refresh")
                pane.discover(Object.assign({}, slow, {attempt: 2}))
            else
                findChild(pane, action).click()
            tryCompare(site, "sampling", 0)
            compare(findChild(pane, "previewStatus").visible, action === "preview1")
        }
        compare(host.downloads, 0)
    }

    function test_preview() {
        if (!linkedSite)
            skip("Run tests/web/preview.py with managed FFmpeg")
        const config = JSON.parse(linkedSite)
        const host = createTemporaryObject(fixture, this, {width: 620})
        const pane = host.pane
        pane.showResources = true
        pane.discover({source: config.origin, url: config.origin + "main.mp4?sig=" + config.secret,
                       title: "正片", protocol: "MP4", cookie: "sid=" + config.secret})
        pane.change(0, {checked: true, name: "我的标题"})
        tryVerify(() => !!findChild(pane, "preview0"))
        findChild(pane, "preview0").click()
        const frame = findChild(pane, "previewFrame")
        verify(!!frame)
        tryCompare(frame, "status", Image.Ready)
        tryCompare(frame, "visible", true)
        let color = null
        verify(frame.grabToImage(result => color = site.stripe(result.image)))
        tryVerify(() => color !== null)
        verify(color.g > 0.8 && color.r < 0.2 && color.b < 0.2, String(color))
        verify(findChild(pane, "previewStatus").text.includes("0:16"))
        pane.discover({source: config.origin, url: config.origin + "master.m3u8?sig=" + config.secret,
                       title: "另一个视频", protocol: "HLS", cookie: "sid=" + config.secret})
        tryVerify(() => !!findChild(pane, "preview1"))
        findChild(pane, "preview1").click()
        compare(frame.status, Image.Null)
        tryCompare(frame, "status", Image.Ready)
        color = null
        verify(frame.grabToImage(result => color = site.stripe(result.image)))
        tryVerify(() => color !== null)
        verify(color.g > 0.8 && color.r < 0.2 && color.b > 0.8, String(color))
        verify(findChild(pane, "previewStatus").text.includes("0:16"))
        host.webProxyUrl = config.origin
        for (const [path, reason] of [["expired.mp4", "授权"], ["big.m3u8", "上限"],
                                     ["locked.m3u8", "明文"], ["slow.mp4", "超时"]]) {
            pane.rows = pane.rows.slice(0, 1)
            pane.discover({source: config.origin, url: "http://preview.invalid/" + path,
                           protocol: path.endsWith("mp4") ? "MP4" : "HLS"})
            tryVerify(() => !!findChild(pane, "preview1"))
            findChild(pane, "preview1").click()
            tryVerify(() => findChild(pane, "previewStatus").text.includes(reason), 13000)
            if (path === "big.m3u8")
                verify(findChild(pane, "previewStatus").text.includes("0:16"))
            compare(frame.status, Image.Null)
            verify(pane.available(pane.rows[1]))
            verify(findChild(pane, "previewSource").visible)
        }
        compare(pane.chosen, 1)
        compare(pane.rows[0].name, "我的标题")
        compare(host.downloads, 0)
    }

    function test_restrictedPreview_data() { return test_selection_data() }
    function test_restrictedPreview(data) {
        Qt.styleHints.colorScheme = data.width < 750 ? Qt.ColorScheme.Dark : Qt.ColorScheme.Light
        const host = createTemporaryObject(fixture, this, {width: data.width})
        const pane = host.pane
        pane.showResources = true
        pane.discover({source: site.url, url: site.url + "blocked.mp4", title: "受限",
                       protocol: "MP4", restricted: "暂不支持受保护的视频"})
        tryVerify(() => !!findChild(pane, "preview0"))
        findChild(pane, "preview0").click()
        const status = findChild(pane, "previewStatus")
        compare(status.text, "暂不支持受保护的视频")
        verify(findChild(pane, "previewSource").visible)
        verify(!pane.available(pane.rows[0]))
        findChild(pane, "closePreview").click()
        verify(!status.visible)
        compare(host.downloads, 0)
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

    function test_takeoverManualReview() {
        const host = createTemporaryObject(fixture, this, {width:620})
        const pane = host.pane
        pane.showResources = pane.selecting = true
        const a = pane.acquisition
        const page = site.url + "manual"
        const media = {source:page, url:site.url + "four.mp4", protocol:"MP4"}
        a.start(page, "选集", [{number:4}, {number:5}])
        a.resume(true)
        a.observe(a.token, media)
        a.sample(a.token, {page, active:4})
        a.timeout(a.token)
        verify(a.paused)
        const manual = findChild(pane, "reviewLater")
        verify(!!manual && manual.visible)
        manual.click()
        compare(a.target.number, 5)
        compare(a.results[0].status, "review")
        compare(a.ready.length, 0)
        a.resume(true)
        a.observe(a.token, media)
        a.sample(a.token, {page, active:5, episode:4})
        a.timeout(a.token)
        verify(!manual.visible)
        a.skip()
        compare(a.state, "done")
        verify(a.choose(0, media.url))
        compare(host.downloads, 0)
        pane.submitEpisodes()
        compare(host.downloads, 1)
        compare(host.submitted.episodeNumber, 4)
    }

    function test_repeatedManifestKeepsRestriction() {
        const host = createTemporaryObject(fixture, this, {width:1100})
        const pane = host.pane
        const media = {source:site.url, url:site.url + "master.m3u8", attempt:1, protocol:"HLS",
                       restricted:"", duration:0}
        pane.discover(Object.assign({}, media, {restricted:"暂不支持直播", duration:75}))
        pane.discover(media)
        verify(!pane.available(pane.rows[0]))
        compare(pane.rows[0].media.duration, 75)
        pane.download(0)
        compare(host.downloads, 0)
        pane.discover(Object.assign({}, media, {attempt:2}))
        verify(pane.available(pane.rows[0]))
        compare(pane.rows[0].media.duration, 0)
    }

    function test_latePlaylistRestriction() {
        const host = createTemporaryObject(fixture, this, {width:1100})
        const pane = host.pane
        const page = site.url + "late"
        pane.present(page, "")
        tryCompare(site, "loaded", "late", 8000)
        const a = pane.acquisition
        a.start(page, "选集", [{number:4}])
        tryCompare(site, "loaded", "held")
        tryCompare(a, "state", "done")
        const url = site.url + "master.m3u8"
        verify(a.choose(0, url))
        compare(a.ready.length, 1)
        site.finishLivePlaylist()
        tryVerify(() => a.ready.length === 0)
        verify(!a.choose(0, url))
        verify(!pane.available(pane.rows.find(r => r.media.url === url)))
        compare(pane.rows.length, 2)
        pane.shutdown()
    }

    function test_changedIdentity() {
        const host = createTemporaryObject(fixture, this, {width:1100})
        const pane = host.pane
        const page = site.url + "buttons"
        pane.present(page, "")
        tryCompare(site, "loaded", "buttons", 8000)
        const a = pane.acquisition
        for (const row of [{number:1, seasonId:"s1"}, {number:1, seasonId:"s2", episodeId:"old"}]) {
            a.start(page, "选集", [row], "示例剧")
            tryVerify(() => a.paused || site.loaded === "changed", 3000)
            compare(site.loaded, "buttons", "不应点击已换季或换集的按钮")
            verify(a.paused)
            a.reset()
        }
        a.start(page, "选集", [{number:5, seasonId:"sea-s2", href:site.url + "recovery"}], "海边")
        tryCompare(a, "paused", true, 4000)
        compare(a.ready.length, 0)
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

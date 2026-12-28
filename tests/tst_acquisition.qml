import QtQuick
import QtTest
import "../src/app" as App

TestCase {
    name: "Acquisition"
    Component {
        id: fixture
        App.EpisodeAcquisition {
            property var visits: []
            onOpenPage: (token, page, href) => visits = visits.concat(href)
        }
    }

    function start(numbers) {
        const a = createTemporaryObject(fixture, this)
        a.start("https://site/show", "选集", numbers.map(number =>
            ({number, href:"https://site/" + number})))
        return a
    }

    function play(a, url) {
        const source = a.target.href
        a.observe(a.token, {source, url, protocol:"MP4"})
        const info = {page:source, active:a.target.number, episode:a.target.number,
                      declared:url, src:url, ready:2, players:1}
        const id = a.token
        a.sample(id, info)
        a.sample(id, info)
    }

    function test_manualAcceptanceDuringRetryLocksOriginalMatch() {
        const a = start([7])
        play(a, "original")
        a.retry(0)
        const retry = a.token
        a.markQueued("original")
        compare(a.state, "done")
        a.observe(retry, {source:"https://site/7", url:"late", protocol:"MP4"})
        a.timeout(retry)
        compare(a.results[0].match.url, "original")
        compare(a.accepted, 1)
        compare(a.ready.length, 0)
    }

    function test_manualSubmissionSharesCandidateAcrossReviews() {
        const a = start([1,2])
        play(a, "one")
        a.markQueued("one")
        a.markQueued("two")
        play(a, "two")
        compare(a.accepted, 2)
        compare(a.ready.length, 0)
        a.reset()
        a.start("https://site/show", "选集", [{number:2, href:"https://site/2"}])
        play(a, "two")
        compare(a.accepted, 1)
    }

    function test_submitOnlyAcceptedEpisodesOnce() {
        const a = start([1,2,4,5,6,7,8,9,10])
        while (a.running) {
            if (a.target.number === 7) {
                a.sample(a.token, {page:a.target.href, active:7, episode:7})
                a.timeout(a.token)
            } else {
                play(a, "video" + a.target.number)
            }
        }
        const tasks = []
        function accept(r) {
            tasks.push(r.match.url)
            return ""
        }
        a.submit(r => r.row.number === 4 ? "队列不可用" : accept(r))
        compare(a.results[2].error, "队列不可用")
        compare(a.ready.length, 1)
        a.submit(accept)
        a.submit(accept)
        compare(tasks, ["video1","video2","video5","video6","video8","video9","video10","video4"])
        a.retry(0)
        compare(a.state, "done")
        a.retry(5)
        play(a, "video7")
        a.submit(accept)
        compare(tasks.length, 9)
        compare(tasks[8], "video7")
        compare(a.visits.length, 10)
        compare(a.accepted, 9)
    }

    function test_reviewSamePage() {
        const a = createTemporaryObject(fixture, this)
        const source = "https://site/show"
        a.start(source, "选集", [{number:7}, {number:8}])
        const first = a.token
        for (const url of ["shared", "seven", "alt"])
            a.observe(first, {source, url, audioLanguages:["zh"]})
        a.sample(first, {page:source, active:7, episode:7, players:3, sources:["shared","seven","alt"]})
        a.observe(a.token, {source, url:"shared", protocol:"MP4"})
        const info = {page:source, active:8, episode:8, players:1, declared:"shared", src:"shared", ready:3}
        a.sample(a.token, info)
        a.sample(a.token, info)
        compare(a.state, "done")
        compare(a.ready.length, 1)
        verify(!a.choose(0, "shared"))
        verify(a.choose(0, "alt"))
        verify(a.choose(0, "seven"))
        a.setLanguage(0, "zh")
        compare(a.ready[0].language, "zh")
        compare(a.ready[0].match.url, "seven")
        a.observe(first, {source, url:"seven", restricted:"受限"})
        compare(a.ready.length, 1)
        compare(a.ready[0].row.number, 8)
        compare(a.results[0].status, "review")
        verify(!a.choose(0, "seven"))
    }

    function test_lateRestrictionForAlreadyPlayingSource() {
        const a = createTemporaryObject(fixture, this)
        const source = "https://site/show"
        a.start(source, "选集", [{number:1}])
        const url = "https://site/master"
        a.observe(a.token, {attempt:0, source, url, protocol:"HLS", duration:10})
        const info = {page:source, active:1, episode:1, players:1, ready:3,
                      declared:url, src:"blob:one", duration:10}
        a.sample(a.token, info)
        a.sample(a.token, info)
        compare(a.ready.length, 1)
        a.metadata(0, {source, url, restricted:"受限"})
        compare(a.ready.length, 0)
        compare(a.results[0].reason, "受限")
    }

    function test_restrictionSurvivesRepeatedDiscovery() {
        const a = start([7])
        const source = a.target.href
        const url = "https://site/seven"
        a.observe(a.token, {source, url, protocol:"MP4", restricted:"受限"})
        play(a, url)
        a.timeout(a.token)
        compare(a.ready.length, 0)
        compare(a.results[0].candidates[0].restricted, "受限")
        verify(!a.choose(0, url))
    }

    function test_retryOnlySeven() {
        const a = start([1,2,4,5,6,7,8,9,10])
        for (const n of [1,2,4,5,6,7,8,9,10]) {
            play(a, n === 7 ? "https://site/trailer.mp4" : a.target.href + ".mp4")
            if (n === 7)
                a.timeout(a.token)
        }
        compare(a.ready.length, 8)
        a.rename(1, "重逢")
        a.rename(5, "归途")
        const old = a.results[5].attempt
        a.retry(5)
        compare(a.target.number, 7)
        play(a, "https://site/7.mp4")
        a.observe(old, {source:"https://site/7", url:"https://site/7.mp4", restricted:"旧结果"})
        compare(a.ready.length, 9)
        compare(a.ready[1].row.name, "重逢")
        compare(a.ready[5].row.name, "归途")
        compare(a.ready[5].row.number, 7)
        compare(a.visits.length, 10)
    }

    function test_interruptions() {
        const a = start([1,2,4,5,6,7])
        play(a, "https://site/main")
        const old = a.token
        a.stop()
        play(a, "https://site/late")
        compare(a.visits.length, 2)
        a.resume()
        compare(a.visits, ["https://site/1","https://site/2","https://site/2"])
        a.observe(old, {source:a.target.href, url:"https://site/late"})
        a.sample(a.token, {page:a.target.href, active:2, episode:2})
        a.timeout(old)
        compare(a.state, "running")
        a.timeout(a.token)
        compare(a.results[1].status, "timeout")
        a.sample(a.token, {page:"https://site/login"})
        compare(a.state, "paused")
        compare(a.target.number, 4)
        a.resume(true)
        play(a, "https://site/four")
        compare(a.visits.length, 5)
        a.timeout(a.token)
        compare(a.state, "paused")
        a.observe(a.token, {source:a.target.href, url:"unverified"})
        a.skip()
        compare(a.results[3].candidates.length, 0)
        play(a, "https://site/main")
        a.timeout(a.token)
        compare(a.results[4].status, "review")
        const info = {page:a.target.href, active:7, episode:7, players:2,
                      sources:["https://site/a","https://site/b"]}
        a.sample(a.token, info)
        compare(a.results.length, 5)
        for (const url of info.sources)
            a.observe(a.token, {source:a.target.href, url})
        a.sample(a.token, info)
        compare(a.results[5].status, "review")
        compare(a.results[5].candidates.length, 2)
        a.reset()
        a.timeout(old)
        compare(a.state, "idle")
        compare(a.results.length, 0)
    }

    function test_hls() {
        const a = start([2,4])
        const url = "https://site/master"
        const master = {source:a.target.href, url, protocol:"HLS", heights:[720,360], audioLanguages:["en"]}
        const info = {page:a.target.href, active:2, episode:2, players:1, ready:2,
                      declared:url, src:"blob:https://site/a", duration:10}
        a.observe(a.token, master)
        a.sample(a.token, info)
        compare(a.results.length, 0)
        a.observe(a.token, Object.assign({}, master, {duration:10}))
        a.sample(a.token, info)
        compare(a.results.length, 0)
        a.sample(a.token, info)
        compare(a.results[0].match.audioLanguages, ["en"])
        play(a, "https://site/ads/show.mp4")
        a.timeout(a.token)
        compare(a.results[1].status, "review")
    }

    function test_loginAndConflictingSelection() {
        const a = start([4,5])
        const info = {page:a.target.href, active:4, episode:4, login:true}
        a.sample(a.token, info)
        compare(a.state, "paused")
        a.resume(true)
        a.sample(a.token, Object.assign({}, info, {login:false, needsPlay:true}))
        a.timeout(a.token)
        compare(a.state, "paused")
        a.resume(true)
        a.sample(a.token, {page:a.target.href, active:4, episode:5})
        a.timeout(a.token)
        compare(a.state, "paused")
        compare(a.visits.length, 1)
    }

    function test_lateSelectionAfterRetry() {
        const a = createTemporaryObject(fixture, this)
        const source = "https://site/show"
        a.start(source, "选集", [{number:4, href:""}])
        const stale = a.token
        a.stop()
        a.resume()
        const id = a.token
        const media = {source, url:"four", protocol:"MP4"}
        const info = {page:source, active:2, episode:4, players:1, ready:3,
                      declared:"four", src:"four"}
        a.sample(id, {page:source, initial:true, clicked:true, active:2, src:"two"})
        a.observe(stale, media)
        a.sample(id, info)
        a.sample(id, info)
        compare(a.state, "running")
        info.active = 4
        a.sample(id, info)
        a.sample(id, info)
        compare(a.results.length, 0)
        a.observe(id, media)
        a.sample(id, info)
        a.sample(stale, {page:"https://site/other"})
        a.sample(id, info)
        compare(a.results[0].match.url, "four")
        a.reset()
        a.observe(id, media)
        a.sample(id, info)
        compare(a.results.length, 0)
    }

    function test_samePageTakeoverAndReview() {
        const a = createTemporaryObject(fixture, this)
        const source = "https://site/show"
        a.start(source, "选集", [4,7,8].map(number => ({number, href:""})))
        const old = a.token
        a.sample(old, {page:source, initial:true, clicked:true, active:2, src:"blob:old"})
        a.observe(old, {source, url:"five"})
        a.sample(old, {page:source, active:2, episode:4})
        a.timeout(old)
        compare(a.state, "paused")
        compare(a.target.number, 4)
        a.resume(true)
        const info = {page:source+"#4", active:4, episode:4, players:1, ready:3,
                      src:"blob:old", declared:"four", duration:10}
        a.observe(a.token, {source, url:"four", protocol:"HLS", duration:10})
        a.sample(a.token, info)
        a.sample(a.token, info)
        compare(a.results.length, 0)
        info.src = "blob:new"
        a.sample(a.token, info)
        a.sample(a.token, info)
        compare(a.results[0].match.url, "four")
        const id = a.token
        for (const url of ["ad","seven","alternate","eight"])
            a.observe(id, {source, url})
        a.sample(id, {page:source, active:7, episode:7, players:2, sources:["seven","alternate"]})
        compare(a.target.number, 8)
        compare(a.results[1].status, "review")
        compare(a.results[1].candidates.map(c => c.url), ["seven","alternate"])
        a.sample(a.token, {initial:true, page:source, active:7, clicked:true})
        a.sample(a.token, {page:source, active:9, episode:9})
        compare(a.state, "paused")
        a.stop()
        a.resume()
        a.sample(id, info)
        a.timeout(id)
        compare(a.target.number, 8)
        a.reset()
        a.sample(id, info)
        compare(a.state, "idle")
    }

    function test_serial() {
        const numbers = [1,2,4,5,6,7,8,9,10]
        const a = start(numbers)
        for (const n of numbers) {
            compare(a.target.number, n)
            a.observe(a.token, {source:a.target.href, url:"https://site/preview/ad.mp4"})
            play(a, "https://site/video/" + n)
        }
        compare(a.visits, numbers.map(n => "https://site/" + n))
        compare(a.results.map(r => r.match.url), numbers.map(n => "https://site/video/" + n))
        compare(a.state, "done")
    }
}

import QtQuick

QtObject {
    id: run
    property string state: "idle"
    readonly property bool active: state !== "idle"
    readonly property bool running: state === "running"
    readonly property bool paused: state === "paused"
    readonly property string hint: paused ? qsTr("第 %1 集待接管").arg(target?.number)
        : state === "done" ? (accepted === batch.length ? qsTr("已加入队列") : qsTr("获取完成，待确认"))
        : state === "stopped" ? qsTr("获取已停止") : ""
    property string originPage
    property string show
    property string label
    readonly property bool samePage: !!target && !target.href
    property string beforeSource
    property int beforeNumber: 0
    signal switchPage(int token, string page, string label, var row, string show)
    property var batch: []
    property var results: []
    property int retryIndex: -1
    property bool detached: false
    readonly property int accepted: results.filter(r => r.status === "queued").length
    readonly property var ready: results.filter((r,i) => !!r.match && r.status !== "queued" && i !== retryIndex)

    // 会话内两种入口共享，返回选集清除本批结果时仍保留。
    property var queuedUrls: []
    signal candidateQueued(string url)
    signal episodeQueued(int number)

    function markQueued(url) {
        if (!queuedUrls.includes(url)) {
            queuedUrls = queuedUrls.concat(url)
            candidateQueued(url)
        }
        const index = results.findIndex(r => r.match?.url === url && r.status !== "queued")
        if (index >= 0) {
            // 补取期间手选原匹配成功，废弃补取轮次，迟到结果不能覆盖已接受项。
            if (index === retryIndex) {
                retryIndex = -1
                next()
            }
            update(index, {status:"queued", error:""})
            episodeQueued(results[index].row.number)
        }
    }

    function submit(enqueue) {
        if (state !== "done")
            return
        for (const r of ready) {
            const index = results.indexOf(r)
            const error = enqueue(r)
            if (error)
                update(index, {error})
            else
                markQueued(r.match.url)
        }
    }

    function rename(index, name) {
        update(index, {row:Object.assign({}, results[index].row, {name})})
    }

    function retry(index) {
        if (state !== "done" || !results[index] || results[index].status === "queued")
            return
        retryIndex = index
        next()
    }

    function update(index, patch) {
        if (results[index]?.status === "queued")
            return
        const copy = results.slice()
        copy[index] = Object.assign({}, copy[index], patch)
        results = copy
    }

    function conflict(index, url) {
        return results.find((r,i) => i !== index && r.match?.url === url)?.row.number
    }

    function choose(index, url) {
        const match = results[index]?.candidates.find(c => c.url === url)
        if (state !== "done" || results[index]?.status === "queued" || !match || match.restricted || conflict(index, url))
            return false
        update(index, {match, status:"matched", manual:true, language:"", reason:"", error:""})
        if (queuedUrls.includes(url))
            markQueued(url)
        return true
    }

    function unchoose(index) {
        update(index, {match:null, status:"review", manual:false, language:"", error:""})
    }

    function setLanguage(index, language) {
        if (!language || results[index].match?.audioLanguages?.includes(language))
            update(index, {language})
    }
    readonly property var target: retryIndex >= 0 ? results[retryIndex]?.row : batch[results.length]
    property int token: 0
    property var candidates: []
    property bool verified: false
    property bool incompleteEvidence: false
    readonly property bool canReviewLater: paused && incompleteEvidence && candidates.some(c => !c.restricted)
    property string previousSource
    property Timer deadline: Timer {
        interval: 12000
        onTriggered: run.timeout(run.token)
    }
    signal openPage(int token, string page, string href)
    signal released()

    function start(page, group, selected, title = "") {
        if (state !== "idle" || !selected.length || selected.some(r => !!r.href !== !!selected[0].href))
            return
        originPage = page
        show = title
        label = group
        batch = selected.slice()
        next()
    }

    function next() {
        deadline.stop()
        detached = false
        ++token
        verified = false
        incompleteEvidence = false
        previousSource = ""
        candidates = []
        state = target ? "running" : "done"
        if (target) {
            deadline.start()
            beforeSource = ""
            beforeNumber = 0
            if (samePage)
                switchPage(token, originPage, label, target, show)
            else
                openPage(token, originPage, target.href)
        } else {
            released()
        }
    }

    function pause(id, keepForReview = false) {
        if (id !== token)
            return
        incompleteEvidence = keepForReview
        if (!running)
            return
        deadline.stop()
        previousSource = ""
        state = "paused"
    }

    function pauseForRecovery() {
        pause(token)
        if (paused) {
            detached = true
            ++token
            candidates = []
        }
        released()
    }

    function stop() {
        if (!running && !paused)
            return
        deadline.stop()
        ++token
        state = "stopped"
        released()
    }

    function reset() {
        stop()
        state = "idle"
        retryIndex = -1
        batch = []
        results = []
        candidates = []
        originPage = label = show = beforeSource = ""
    }

    function resume(onTarget = false) {
        if (paused && onTarget && !detached) {
            verified = false
            incompleteEvidence = false
            state = "running"
            deadline.start()
        } else if (paused || state === "stopped") {
            next()
        }
    }

    function skip() {
        if (paused) {
            candidates = []
            finish("skipped")
        }
    }

    function reviewLater() {
        if (canReviewLater)
            finish("review", null, qsTr("网页未提供完整集号，请预览并确认是第 %1 集后再采用。").arg(target.number))
    }

    function timeout(id) {
        if (id !== token || !running)
            return
        if (!verified)
            pause(id, incompleteEvidence)
        else
            finish(candidates.length ? "review" : "timeout")
    }

    function mergeMedia(old, media) {
        return Object.assign({}, old, media, {
            restricted:media.restricted || old?.restricted || "",
            duration:media.duration > 0 ? media.duration : old?.duration || 0
        })
    }

    function metadata(id, media) {
        // 启动时已在播放的同页候选沿用原请求轮次（可能为 0）。
        const belongs = c => c.attempt === id && c.source === media.source && c.url === media.url
        if (candidates.some(belongs))
            observe(token, media)
        for (const result of results) {
            if (result.candidates.some(belongs))
                observe(result.attempt, media)
        }
    }

    function observe(id, media) {
        if (id === token && (running || paused) && media.source === (target.href || originPage)) {
            const old = candidates.find(c => c.url === media.url)
            candidates = candidates.filter(c => c !== old).concat(mergeMedia(old, media))
            return
        }
        // 已完成的轮次只接受已知候选的更新。重取后旧轮次不再命中。
        const index = results.findIndex(r => r.attempt === id)
        const r = results[index]
        const old = r?.candidates.find(c => c.source === media.source && c.url === media.url)
        if (!old)
            return
        const next = mergeMedia(old, media)
        const patch = {candidates:r.candidates.map(c => c === old ? next : c)}
        if (r.match?.url === next.url) {
            patch.match = next.restricted ? null : next
            if (next.restricted)
                Object.assign(patch, {status:"review", manual:false, reason:next.restricted, language:"", error:""})
        }
        update(index, patch)
    }

    function sample(id, info) {
        if (id !== token || !running)
            return
        const here = samePage ? info.page.split("#")[0] === originPage.split("#")[0]
                              : info.page === target.href
        if (!here || info.login || (show && (samePage || info.show) && info.show !== show)
                || (target.seasonId && info.seasonId && target.seasonId !== info.seasonId)
                || (target.episodeId && info.episodeId && target.episodeId !== info.episodeId)) {
            candidates = []
            pause(id)
            return
        }
        if (samePage && info.initial) {
            beforeNumber = info.active || info.episode || 0
            beforeSource = info.clicked ? info.src || "" : ""
            return
        }
        // 旧选中态可晚于播放器更新，第三个集号则说明切换已被打断。
        if (samePage && info.active && info.active !== target.number
                && (verified || info.active !== beforeNumber)) {
            pause(id)
            return
        }
        const previous = previousSource
        previousSource = ""
        // 缺少选中态或播放器集号时只允许人工核对。明确指向另一集时不开放关联。
        incompleteEvidence = (!info.active || info.active === target.number)
                          && (!info.episode || info.episode === target.number)
                          && (!info.active || !info.episode) && !info.needsPlay
        verified = info.active === target.number && info.episode === target.number && !info.needsPlay
        if (!verified)
            return
        if (info.players > 1) {
            // 播放器可能早于网络候选到达。等各自的声明都到齐，否则等到总时限。
            if (info.sources?.length === info.players
                    && info.sources.every(url => candidates.some(c => c.url === url))) {
                candidates = candidates.filter(c => info.sources.includes(c.url))
                finish("review", null, qsTr("本集有多个播放器声明了视频，请预览后选择正片"))
            }
            return
        }
        const match = candidates.find(c => c.url === info.declared && !c.restricted)
        if ((samePage && beforeSource && info.src === beforeSource) || !match || info.players !== 1 || !(info.ready >= 2)
                || /[\/_.-](ads?|preroll|preview|trailer|intro)([\/_.?-]|$)/i.test(match.url)
                || conflict(retryIndex, match.url))
            return
        // blob 本身不标识来源。声明、唯一已加载清单和播放器时长必须互相印证。
        const loaded = candidates.filter(c => c.protocol === "HLS" && c.duration > 0)
        const confirmed = match.protocol === "MP4" ? info.src === match.url
            : info.src?.startsWith("blob:") && loaded.length === 1 && loaded[0] === match
              && Math.abs(match.duration - info.duration) < 0.5
        if (confirmed) {
            previousSource = JSON.stringify([match.url, info.src])
            if (previousSource === previous)
                finish("matched", match)
        }
    }

    function finish(status, match = null, reason = "") {
        const result = {row:target, candidates, status, match, reason, attempt:token, language:""}
        if (retryIndex >= 0) {
            const copy = results.slice()
            copy[retryIndex] = result
            results = copy
            retryIndex = -1
        } else {
            results = results.concat(result)
        }
        if (match && queuedUrls.includes(match.url))
            markQueued(match.url)
        next()
    }
}

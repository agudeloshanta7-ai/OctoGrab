// 在顶层文档按需读取。只接受有选集语义的可见分组和带明确集号的控件。
(action => {
    const buttons = []
    const visible = node => node.getClientRects().length > 0 &&
        node.checkVisibility({checkOpacity: true, checkVisibilityCSS: true})
    const clean = text => (text || "").replace(/\s+/g, " ").trim()
    const headings = [...document.querySelectorAll("h1")].filter(visible)
    const show = headings.length === 1 ? clean(headings[0].innerText) : ""
    const selector = 'nav,[role="group"],[role="navigation"],section[aria-label],.episode-list,.episodes'
    const groups = []
    const publicId = value => /^[A-Za-z0-9_-]{1,64}$/.test(value || "") ? value : ""
    const labels = new Set()
    let count = 0
    for (const group of document.querySelectorAll(selector)) {
        if (!visible(group) || group.closest("aside,footer")) continue
        const label = clean(group.getAttribute("aria-label"))
        if (!/选集|剧集列表|episodes?\b/i.test(label) && !group.matches(".episode-list,.episodes")) continue
        if (/推荐|预告|分页|花絮|trailer/i.test(label)) continue
        const name = [label, group.dataset.season && "季 " + group.dataset.season,
                      group.dataset.line && "线路 " + group.dataset.line].filter(Boolean).join(" · ") || "选集"
        if (name.length > 100 || groups.length >= 32) return {}
        const items = []
        for (const node of group.querySelectorAll("a[href],button")) {
            if (node.closest(selector) !== group) continue
            if (!visible(node) || node.matches(':disabled') || node.closest('[inert],[aria-disabled=true],[aria-hidden=true],[hidden]') ||
                node.closest('aside,[aria-label*="推荐"],[aria-label*="分页"],[aria-label*="预告"],.pagination,.recommendations')) continue
            const text = clean(node.innerText)
            if (/预告|花絮|推荐|trailer|preview/i.test(text + " " + node.title + " " + node.getAttribute("aria-label"))) continue
            const match = /^(?:第\s*(\d{1,4})\s*集|(?:ep\.?|episode)\s*(\d{1,4})\b)(?:[\s:：·\-]+(.+))?$/i.exec(text)
            if (!match) continue
            const number = Number(match[1] || match[2])
            if (!number) continue
            let href = ""
            if (node instanceof HTMLAnchorElement) {
                let url
                try { url = new URL(node.href) } catch { continue }
                if (!/^https?:$/.test(url.protocol) || url.origin !== location.origin ||
                    url.username || url.password || url.href.length > 4096 ||
                    !node.getAttribute("href").trim() || node.getAttribute("href").trim().startsWith("#")) continue
                href = url.href
            } else if (!(node instanceof HTMLButtonElement) || node.form) continue
            if (++count > 1000) return {}
            const active = ["true", "page"].includes(node.getAttribute("aria-current"))
            if (!href && name === action.label && number === action.number)
                buttons.push(node)
            items.push({number, href, active, episodeId: publicId(node.dataset.episodeId),
                        title: (match[3] || clean(node.title)).slice(0, 160)})
        }
        if (!items.length) continue
        if (labels.has(name)) return {}
        labels.add(name)
        groups.push({label: name, items, seasonId: publicId(group.dataset.seasonId)})
    }
    const articles = [...document.querySelectorAll('[itemtype="https://schema.org/TVEpisode"]')].filter(visible)
    const article = articles.length === 1 ? articles[0] : null
    const labelsForEpisode = article?.querySelectorAll('[itemprop="episodeNumber"]')
    const text = labelsForEpisode?.length === 1 ? clean(labelsForEpisode[0].content || labelsForEpisode[0].innerText) : ""
    const episode = Number(/^(?:第\s*(\d{1,4})\s*集|(?:ep\.?|episode)?\s*(\d{1,4}))$/i.exec(text)?.slice(1).find(Boolean) || 0)
    const videos = [...(article?.querySelectorAll('[itemprop="video"] video') || [])].filter(visible)
    const player = videos.length === 1 ? videos[0] : null
    const sources = videos.map(video => {
        const links = video.closest('[itemprop="video"]').querySelectorAll('[itemprop="contentUrl"]')
        return links.length === 1 ? links[0].href || links[0].content : ""
    })
    const playback = {
        page: location.href, show, episode, players: videos.length, sources, declared: sources[0],
        needsPlay: (player?.paused && !player.readyState && !player.autoplay) ||
            (!videos.length && [...document.querySelectorAll('main button,main [role="button"]')]
                .some(n => visible(n) && /^(点击|继续|开始)?播放(正片)?$|^play$/i.test(clean(n.innerText)))),
        login: [...document.querySelectorAll('input[type=password],input[autocomplete="one-time-code"]')].some(visible),
        src: player?.currentSrc, ready: player?.readyState, duration: player?.duration
    }
    if (action.candidate) {
        // 不按页面地址给预取、广告或上一集迟到的请求贴集号。
        if (!episode || playback.players !== 1 ||
            (playback.src !== action.candidate && playback.declared !== action.candidate)) return {}
        const current = groups.flatMap(g => g.items.filter(r => r.active)
            .map(r => ({...r, seasonId:g.seasonId})))
        if (current.length > 1 || (current.length && current[0].number !== episode)) return {}
        return {episodeNumber:episode, show:show.slice(0, 160),
                seasonId:current[0]?.seasonId, episodeId:current[0]?.episodeId}
    }
    if (action.number) {
        const group = groups.find(g => g.label === action.label)
        const targets = group?.items.filter(r => r.number === action.number)
        const selected = group?.items.filter(r => r.active)
        if (location.href.split("#")[0] !== action.page || (action.show && action.show !== show)
            || playback.login || buttons.length !== 1 || targets?.length !== 1 || selected.length > 1
            || (action.seasonId && group.seasonId !== action.seasonId)
            || (action.episodeId && targets[0].episodeId !== action.episodeId))
            return {}
        playback.initial = true
        if (!targets[0].active && episode !== action.number) {
            playback.clicked = true
            buttons[0].click()
        }
    }
    return {show: show.length <= 160 ? show : "", groups, playback}
})

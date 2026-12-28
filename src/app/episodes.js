// 在顶层文档按需读取。只接受有选集语义的可见分组和带明确集号的控件。
(() => {
    const visible = node => node.getClientRects().length > 0 &&
        node.checkVisibility({checkOpacity: true, checkVisibilityCSS: true})
    const clean = text => (text || "").replace(/\s+/g, " ").trim()
    const headings = [...document.querySelectorAll("h1")].filter(visible)
    const show = headings.length === 1 ? clean(headings[0].innerText) : ""
    const selector = 'nav,[role="group"],[role="navigation"],section[aria-label],.episode-list,.episodes'
    const groups = []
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
            if (!visible(node) || node.disabled || node.getAttribute("aria-disabled") === "true" ||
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
            items.push({number, href, title: (match[3] || clean(node.title)).slice(0, 160)})
        }
        if (!items.length) continue
        if (labels.has(name)) return {}
        labels.add(name)
        groups.push({label: name, items})
    }
    return {show: show.length <= 160 ? show : "", groups}
})()

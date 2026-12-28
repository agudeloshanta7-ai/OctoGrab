// Fixed, top-document script. Only the requested integer comes from the host.
(wanted => {
    function visible(node) {
        return node.checkVisibility({checkOpacity: true, checkVisibilityCSS: true}) &&
            node.getBoundingClientRect().width > 0 && node.getBoundingClientRect().height > 0;
    }
    function number(node) {
        const text = node?.textContent.trim();
        return Number(/^第\s*(\d{1,4})\s*集$/.exec(text)?.[1] || 0);
    }
    const groups = Array.from(document.querySelectorAll('nav[aria-label="选集"]')).filter(visible);
    if (groups.length !== 1) return {};
    const items = Array.from(groups[0].querySelectorAll('a[href], button[type=button]'))
        .filter(item => visible(item) && !item.disabled && item.getAttribute("aria-disabled") !== "true");
    if (wanted) {
        const matches = items.filter(item => number(item) === wanted);
        if (matches.length !== 1) return {};
        const target = matches[0];
        if (target instanceof HTMLAnchorElement && new URL(target.href).origin === location.origin)
            return {href: target.href};
        if (target instanceof HTMLButtonElement && !target.form) {
            target.click();
            return {same: true};
        }
        return {};
    }
    const selected = items.filter(item => item.getAttribute("aria-current") === "true");
    // A second player makes the source ambiguous, not the selected episode.
    const episodes = Array.from(document.querySelectorAll('main [itemtype="https://schema.org/TVEpisode"]'))
        .filter(visible);
    const article = episodes.length === 1 ? episodes[0] : null;
    const video = article ? Array.from(article.querySelectorAll('[itemprop="video"] video')).filter(visible) : [];
    const player = video.length === 1 ? video[0] : null;
    const links = article?.querySelectorAll('[itemprop="video"] link[itemprop="contentUrl"]');
    return {
        page: location.href, active: selected.length === 1 ? number(selected[0]) : 0,
        episode: number(article?.querySelector('[itemprop="episodeNumber"]')),
        declared: links?.length === 1 ? links[0].href : "",
        src: player?.currentSrc || "", ready: player?.readyState || 0
    };
})(%1)

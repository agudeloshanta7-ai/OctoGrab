import QtQuick

QtObject {
    property var groups: []
    property int current: 0
    property string feedback
    readonly property var group: groups[current]
    readonly property var rows: group?.rows ?? []
    readonly property var selected: rows.filter(r => r.checked && !r.unavailable)
    readonly property int pending: groups.reduce((n,g) => n + g.rows.filter(r => r.checked).length, 0)

    readonly property int unmatched: rows.filter(r => r.checked && r.unavailable).length
    readonly property var available: rows.filter(r => !r.unavailable)
    readonly property string gaps: missing(1, rows.length ? rows[rows.length - 1].number : 0)
    property bool recognized: false
    onCurrentChanged: feedback = ""

    function missing(first, last) {
        const numbers = new Set(available.map(r => r.number))
        const ranges = []
        for (let i = first; i <= last; ++i) {
            if (numbers.has(i))
                continue
            const start = i
            while (i < last && !numbers.has(i + 1))
                ++i
            ranges.push(start === i ? String(i) : start + "–" + i)
        }
        return ranges.join("、")
    }

    // 同号异址、同址异号和重复按钮都不能唯一定位。只折叠同号同址的链接。
    function reconcile(items, previous) {
        const byNumber = new Map()
        const links = new Map()
        for (const item of items) {
            const old = byNumber.get(item.number)
            const row = old || {number: item.number, href: item.href, title: item.title, episodeId: item.episodeId,
                                checked: false, name: ""}
            if (old && old.episodeId !== item.episodeId)
                row.episodeId = ""
            if (old && (!item.href || item.href !== old.href))
                old.conflict = true
            byNumber.set(item.number, row)
            if (item.href) {
                if (links.has(item.href) && links.get(item.href) !== row)
                    links.get(item.href).conflict = row.conflict = true
                links.set(item.href, row)
            }
        }
        const result = Array.from(byNumber.values())
        for (const row of result)
            row.unavailable = !!row.conflict
        for (const old of previous) {
            if (!old.checked && !old.name)
                continue
            const row = byNumber.get(old.number)
            if (row && !row.conflict && row.href === old.href && (row.href || row.title === old.title)
                    && (!old.episodeId || old.episodeId === row.episodeId)) {
                row.checked = old.checked
                row.name = old.name
            } else {
                result.push(Object.assign({}, old, {unavailable: true}))
            }
        }
        return result.sort((a,b) => a.number - b.number)
    }

    function read(page, show, found, site = "") {
        feedback = ""
        const active = group?.key
        const previous = new Map(groups.map(g => [g.key, g]))
        const next = []
        const ids = new Map()
        for (const g of found) {
            const key = JSON.stringify([page, show, g.label, g.seasonId])
            const rows = reconcile(g.items, previous.get(key)?.rows ?? [])
            for (const row of rows) {
                row.seasonId = g.seasonId
                if (!row.episodeId || row.unavailable)
                    continue
                // 没有剧季范围时，两组复用同一 ID 可能是各季自己的编号。
                const scope = JSON.stringify([g.seasonId, row.episodeId])
                const other = ids.get(scope)
                if (other && (!g.seasonId || other.number !== row.number))
                    other.episodeId = row.episodeId = ""
                ids.set(scope, row)
            }
            next.push({key, page, site, show, label: g.label, rows})
            previous.delete(key)
        }
        recognized = next.some(g => g.rows.some(r => !r.unavailable))
        for (const old of previous.values()) {
            const rows = reconcile([], old.rows)
            if (rows.length || (old.key === active && old.page === page))
                next.push(Object.assign({}, old, {rows, stale: true}))
        }
        groups = next
        current = Math.max(0, next.findIndex(g => g.key === active && (!recognized || g.page === page)))
    }

    function reset() {
        groups = []
        current = 0
        recognized = false
        feedback = ""
    }

    function removeUnmatched(index) {
        if (rows[index]?.unavailable && !rows[index].conflict)
            update(rows.filter((r,i) => i !== index))
    }

    function update(rows) {
        const next = groups.slice()
        next[current] = Object.assign({}, group, {rows})
        groups = next
    }

    function editAvailableByNumber(number, patch) {
        const index = rows.findIndex(r => !r.unavailable && r.number === number)
        if (index >= 0)
            edit(index, patch)
    }

    function edit(index, patch) {
        const next = rows.slice()
        next[index] = Object.assign({}, rows[index], patch)
        update(next)
    }

    function selectAll(checked) {
        feedback = ""
        update(rows.map(r => r.unavailable ? r : Object.assign({}, r, {checked})))
    }

    function selectRange(start, end) {
        if (!/^[0-9]{1,4}$/.test(start) || !/^[0-9]{1,4}$/.test(end)
                || Number(start) < 1 || Number(start) > Number(end)) {
            feedback = qsTr("请输入 1–9999 的集号，起始集不能大于结束集。")
            return
        }
        const gaps = missing(Number(start), Number(end))
        feedback = gaps ? qsTr("未识别或有冲突：%1").arg(gaps) : ""
        update(rows.map(r => r.unavailable ? r : Object.assign({}, r, {
            checked: r.number >= Number(start) && r.number <= Number(end)
        })))
    }
}

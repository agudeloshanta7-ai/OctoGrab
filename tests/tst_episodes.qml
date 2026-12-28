import QtQuick
import QtTest
import "../src/app" as App

TestCase {
    name: "Episodes"
    when: windowShown

    Component { id: fixture; App.EpisodeSelection {} }

    function group(numbers, label = "第一季 · 线路 A") {
        return {label, items: numbers.map(n => ({number: n, href: "https://example.org/" + n, title: "标题" + n}))}
    }

    function test_refresh() {
        const s = createTemporaryObject(fixture, this)
        const page = "https://example.org/show"
        const other = group([1], "第二季 · 线路 B")
        s.read(page, "海边", [group([1,2,3,4,5]), other])
        s.selectRange("1","10")
        compare(s.pending, 5)
        verify(s.feedback.includes("6–10"))
        s.edit(0, {name: "开端"})
        s.read(page, "海边", [other, group([10,9,8,7,6,1,2,3,4,5])])
        compare(s.current, 1)
        compare(s.selected.length, 5)
        compare(s.selected[0].name, "开端")
        s.current = 0
        compare(s.selected.length, 0)
        const changed = group([1,2,2,4,5])
        changed.items[0].href += "/changed"
        changed.items[2].href += "/different"
        s.read(page, "海边", [other, changed])
        s.current = 1
        compare(s.selected.map(r => r.number), [4,5])
        compare(s.pending, 5)
        compare(s.rows.find(r => r.name === "开端").unavailable, true)
        verify(s.rows.some(r => r.conflict))
        s.read(page, "", [])
        compare(s.pending, 5)
        compare(s.selected.length, 0)
        s.read(page, "海边", [group([1,2,3,4,5])])
        compare(s.selected.length, 5)
        compare(s.selected[0].name, "开端")
    }

    function test_changedEpisodeIdKeepsOriginalSelectionUnmatched() {
        const s = createTemporaryObject(fixture, this)
        const page = "https://example.org/show"
        const g = group([4])
        g.items[0].episodeId = "first"
        s.read(page, "海边", [g])
        s.edit(0, {checked:true, name:"重逢"})
        g.items[0].episodeId = "second"
        s.read(page, "海边", [g])
        compare(s.unmatched, 1)
        compare(s.available[0].name, "")
        compare(s.selected.length, 0)
        g.items[0].episodeId = "first"
        s.read(page, "海边", [g])
        compare(s.selected[0].name, "重逢")
    }

    function test_reusedEpisodeIdAcrossSeasons() {
        const s = createTemporaryObject(fixture, this)
        const first = group([1], "第一季")
        const second = group([1], "第二季")
        first.items[0].episodeId = second.items[0].episodeId = "1"
        s.read("https://example.org/show", "海边", [first, second])
        compare(s.groups.length, 2)
        verify(s.groups.every(g => !g.rows[0].episodeId))
        s.reset()
        first.seasonId = "s1"
        second.seasonId = "s2"
        s.read("https://example.org/show", "海边", [first, second])
        compare(s.groups.length, 2)
        verify(s.groups.every(g => g.rows[0].episodeId === "1"))
    }

    function test_conflicts() {
        const s = createTemporaryObject(fixture, this)
        const g = group([1,1,2,3,3,4])
        g.items[1].href = g.items[2].href
        for (const item of g.items.slice(3))
            item.href = ""
        s.read("https://example.org/show", "海边", [g])
        s.selectAll(true)
        compare(s.selected.map(r => r.number), [4])
        compare(s.gaps, "1–3")
    }

    function test_missingLine() {
        const s = createTemporaryObject(fixture, this)
        const page = "https://example.org/show"
        const a = group([1,2])
        const b = group([1,2], "第一季 · 线路 B")
        s.read(page, "海边", [a,b])
        s.selectAll(true)
        s.read(page, "海边", [b])
        compare(s.group.label, a.label)
        compare(s.unmatched, 2)
        compare(s.available.length, 0)
        s.read(page, "海边", [b,a])
        compare(s.group.label, a.label)
        compare(s.selected.length, 2)
    }

    function test_range() {
        const s = createTemporaryObject(fixture, this)
        s.read("https://example.org/show", "海边", [group([10,9,8,7,6,5,4,3,2,1,1])])
        compare(s.selected.length, 0)
        s.selectRange("1", "10")
        s.edit(2, {checked: false})
        compare(s.selected.map(r => r.number), [1,2,4,5,6,7,8,9,10])
        for (const start of ["0", "11", "1.5", "1e0", ""]) {
            s.selectRange(start, "10")
            verify(s.feedback.length > 0)
            compare(s.pending, 9)
        }
        s.selectAll(false)
        compare(s.pending, 0)
        s.selectAll(true)
        compare(s.pending, 10)
    }
}

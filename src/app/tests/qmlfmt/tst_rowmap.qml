// The row / details byte maps of a multi-file task (#26): same output as before, and O(files + segments) element
// reads per tick instead of files x segments. A Proxy counts every indexed read of the segment / file lists, as
// each read of a model list role costs a whole role read and a new JS object in the real row.
import QtQuick
import QtTest
import "../../../../qml/Fmt.js" as Fmt
import "../../../../qml/F3Segments.js" as Seg

TestCase {
    name: "RowMap"

    // the helpers as they were before #26 (reference output)
    function oldRowMapSegments(t) {
        if (!t || !(t.total > 0) || t.engine === "bt" || t.engine === "hls" || t.engine === "dash") return null
        const segs = t.segments || []
        const files = t.files || []
        if (Fmt.fileCount(t.fileCount, files) === 0)
            return segs.length > 0 ? segs : null
        const out = []
        let at = 0
        for (let i = 0; i < files.length; ++i) {
            const f = files[i]
            if (f.wanted === false) continue
            if (!(f.size >= 0)) return null
            const mine = segs.filter(s => s.file === i && s.taskBegin >= 0)
            if (mine.length > 0)
                for (const s of mine)
                    out.push({ begin: s.taskBegin, end: s.taskEnd >= 0 ? s.taskEnd : at + f.size, done: s.done || 0, state: s.state })
            else if (f.size > 0 && f.done >= f.size) out.push({ begin: at, end: at + f.size, done: f.size, state: "done" })
            else if (!(f.done > 0)) { if (f.size > 0) out.push({ begin: at, end: at + f.size, done: 0, state: "pending" }) }
            else return null
            at += f.size
        }
        return out.length > 0 && at > 0 ? out : null
    }
    function oldFileRows(files, segments) {
        return (files || []).map((f, row) => {
            const own = (f.segments || []).length ? f.segments : (segments || []).filter(s => s.file === row)
            const size = Math.max(0, f.size || 0)
            const done = Math.max(0, f.done || 0)
            const kind = f.wanted === false ? "skipped" : size > 0 && done >= size ? "done"
                       : own.length > 0 ? "active" : done > 0 ? "partial" : "waiting"
            return Object.assign({}, f, { row: row, size: size, done: done, segments: own, kind: kind,
                                          speed: own.reduce((n, s) => n + (s.speed || 0), 0), live: Seg.liveCount(own) })
        })
    }
    function oldTaskMap(t) {
        const files = t.files || [], segs = t.segments || []
        if (files.length <= 1 || segs.length === 0) return { segments: segs, total: t.total > 0 ? t.total : 0 }
        if (files.some(f => !(f.size > 0))) return { segments: [], total: 0 }
        const out = []
        let base = 0
        files.forEach((f, row) => {
            const own = segs.filter(s => s.file === row)
            if (own.length)
                own.forEach(s => out.push(Object.assign({}, s, { begin: base + s.begin, end: s.end >= 0 ? base + s.end : s.end })))
            else if ((f.done || 0) >= f.size)
                out.push({ begin: base, end: base + f.size, done: f.size, state: "done", speed: 0 })
            base += f.size
        })
        return { segments: out, total: base }
    }

    // nFiles files of `size`; the first `doneFiles` finished, the next `moving` with `perFile` segments each
    function share(nFiles, size, doneFiles, moving, perFile) {
        const files = [], segs = []
        let at = 0
        for (let i = 0; i < nFiles; ++i) {
            const done = i < doneFiles ? size : i < doneFiles + moving ? size / 2 : 0
            files.push({ index: i, path: "share/f" + i, size: size, done: done, wanted: i !== nFiles - 2 })
            if (i >= doneFiles && i < doneFiles + moving)
                for (let k = 0; k < perFile; ++k) {
                    const b = k * size / perFile, e = (k + 1) * size / perFile
                    segs.push({ begin: b, end: e, taskBegin: at + b, taskEnd: at + e, done: (e - b) / 2,
                                state: k % 3 ? "active" : "slow", speed: 1000 + k, file: i })
                }
            if (files[i].wanted) at += size
        }
        return { total: at, engine: "multi", fileCount: nFiles, files: files, segments: segs }
    }

    // a list that counts indexed reads
    function counted(list, counter) {
        return new Proxy(list, { get(target, key) {
            if (typeof key === "string" && /^[0-9]+$/.test(key)) ++counter.reads
            return target[key]
        } })
    }

    function test_rowMapSameOutput() {
        for (const t of [share(10, 1 << 20, 3, 3, 16), share(4, 100, 0, 1, 2), share(1, 100, 0, 1, 4), share(40, 4096, 30, 3, 20)]) {
            compare(JSON.stringify(Fmt.rowMapSegments(t)), JSON.stringify(oldRowMapSegments(t)))
            compare(JSON.stringify(Seg.fileRows(t.files, t.segments)), JSON.stringify(oldFileRows(t.files, t.segments)))
            compare(JSON.stringify(Seg.taskMap(t)), JSON.stringify(oldTaskMap(t)))
        }
    }

    function test_rowMapReadsEachSegmentOnce() {
        const t = share(40, 1 << 20, 10, 10, 30)   // 300 segments, 40 files
        const c = { reads: 0 }
        const segs = counted(t.segments, c)
        const map = Fmt.rowMapSegments(Object.assign({}, t, { segments: segs }))
        verify(map !== null)
        verify(c.reads <= t.segments.length, "rowMapSegments read " + c.reads + " segments for " + t.segments.length)
        c.reads = 0
        Seg.fileRows(t.files, segs)
        verify(c.reads <= t.segments.length, "fileRows read " + c.reads)
        c.reads = 0
        Seg.taskMap(Object.assign({}, t, { segments: segs }))
        verify(c.reads <= t.segments.length, "taskMap read " + c.reads)
    }

    function test_plainListReadsOnce() {
        const c = { reads: 0 }
        const files = share(40, 100, 0, 0, 0).files
        const plain = Fmt.plainList(counted(files, c))
        compare(plain.length, files.length)
        compare(c.reads, files.length)
        compare(JSON.stringify(plain), JSON.stringify(files))
        compare(Fmt.plainList(undefined).length, 0)
    }
}

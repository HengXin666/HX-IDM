// F3Segments: byte-true segment helpers for the details panel (and the list row, see taskMap).
// Segments come from TaskListModel: { begin, end, done, state, speed, file, taskBegin, taskEnd }. For a multi-file
// task `file` is the row in files and begin / end are offsets inside that file; -1 and task offsets otherwise.
.pragma library

// a connection that is moving bytes now
function live(s) { return s.state === "active" || s.state === "slow" }

function segLength(s) { return s.end > s.begin ? s.end - s.begin : -1 }

// bytes written by a segment, never more than its length
function segDone(s) {
    const len = segLength(s)
    const d = Math.max(0, s.done || 0)
    return len >= 0 ? Math.min(len, d) : d
}

function liveCount(segments) { return (segments || []).filter(live).length }

// segments grouped by `file` in one pass, order kept: per-file work is O(files + segments) (#26)
function groupByFile(segments) {
    const out = {}
    const n = segments ? segments.length : 0
    for (let i = 0; i < n; ++i) {
        const s = segments[i]
        if (out[s.file] === undefined) out[s.file] = [s]
        else out[s.file].push(s)
    }
    return out
}

// Per-file rows for a multi-file task: each file with its own segments and a kind:
//   active   it has segments (a block with map and table)
//   done     every byte is on disk (one line, 100%)
//   partial  bytes on disk but no segment list (one line with its %)
//   waiting  nothing yet
//   skipped  unticked in the files tab
function fileRows(files, segments) {
    const byFile = groupByFile(segments)
    return (files || []).map((f, row) => {
        const own = (f.segments || []).length ? f.segments : (byFile[row] || [])
        const size = Math.max(0, f.size || 0)
        const done = Math.max(0, f.done || 0)
        const kind = f.wanted === false ? "skipped"
                   : size > 0 && done >= size ? "done"
                   : own.length > 0 ? "active"
                   : done > 0 ? "partial" : "waiting"
        return Object.assign({}, f, {
            row: row, size: size, done: done, segments: own, kind: kind,
            speed: own.reduce((n, s) => n + (s.speed || 0), 0),
            live: liveCount(own)
        })
    })
}

// The whole task as one byte-true bar: each file at its offset in the task (files laid end to end in their
// order), segments at their real offsets inside it, finished files full. Returns { segments, total };
// total 0 when a file's size is unknown (then there is no honest bar, draw a plain one or none).
// A file with bytes but no segment list is left out: where its bytes sit is not known. A task with no
// segments at all (BT pieces, nothing fetched yet) is returned as is.
function taskMap(t) {
    const files = t.files || [], segs = t.segments || []
    if (files.length <= 1 || segs.length === 0) return { segments: segs, total: t.total > 0 ? t.total : 0 }
    if (files.some(f => !(f.size > 0))) return { segments: [], total: 0 }
    const out = []
    const byFile = groupByFile(segs)
    let base = 0
    files.forEach((f, row) => {
        const own = byFile[row] || []
        if (own.length)
            own.forEach(s => out.push(Object.assign({}, s, { begin: base + s.begin, end: s.end >= 0 ? base + s.end : s.end })))
        else if ((f.done || 0) >= f.size)
            out.push({ begin: base, end: base + f.size, done: f.size, state: "done", speed: 0 })
        base += f.size
    })
    return { segments: out, total: base }
}

// The segment under a byte offset, -1 for none
function indexAt(segments, offset) {
    for (let i = 0; i < segments.length; ++i) {
        const s = segments[i]
        if (offset >= s.begin && (s.end < 0 || offset < s.end)) return i
    }
    return -1
}

// Log lines from the engines can carry English state / engine keys ("已载入 · http · failed"); show them in
// Chinese. Only whole " · "-separated parts that are exactly a key are replaced, so URLs and names stay.
const logWords = {
    failed: "失败", error: "出错", downloading: "下载中", paused: "已暂停", completed: "已完成", queued: "排队中",
    resolving: "解析中", selecting: "待选择", seeding: "做种中", verifying: "校验中", pending: "等待",
    active: "下载中", slow: "较慢", done: "完成", timeout: "超时", retry: "重试", cancelled: "已取消",
    http: "HTTP", https: "HTTPS", ftp: "FTP", bt: "BitTorrent", hls: "HLS", dash: "DASH"
}
function zhLogPart(p) {
    const k = p.trim().toLowerCase()
    return logWords[k] !== undefined ? p.replace(p.trim(), logWords[k]) : p
}
function zhLog(msg) {
    return String(msg).split(" · ").map(zhLogPart).join(" · ")
}

// Display helpers shared by the pages: state labels and tones, icons, sizes, times, and the task row texts
.pragma library

function stateText(s) {
    return ({ queued: qsTr("排队中"), resolving: qsTr("解析中"), selecting: qsTr("等待选择文件"),
              downloading: qsTr("下载中"), paused: qsTr("已暂停"), seeding: qsTr("做种中"),
              verifying: qsTr("校验中"), completed: qsTr("已完成"), failed: qsTr("出错") })[s] || s
}

function stateTone(s) {
    return ({ downloading: "brand", resolving: "info", selecting: "warning", seeding: "success",
              verifying: "info", completed: "success", failed: "danger" })[s] || "neutral"
}

function categoryIcon(c) {
    return ({ video: "film", audio: "music", document: "file-text", archive: "file-archive",
              program: "package", torrent: "magnet", other: "file" })[c] || "file"
}

// Engine ids to names: built-ins, "multi" (one task over several resolved files), and plugin engines
// ("plugin:<id>", "js:<id>", "<vendor>.<name>") shown by their last dotted / colon part
function engineText(e) {
    const known = { http: "HTTP", https: "HTTP", bt: "BitTorrent", hls: "HLS", dash: "DASH", ftp: "FTP",
                    ed2k: "eD2k", multi: qsTr("多文件"),
                    "plugin.quark": qsTr("夸克网盘"), "plugin.uc": qsTr("UC网盘"), "plugin.baidu": qsTr("百度网盘") }
    if (!e) return ""
    if (known[e]) return known[e]
    const s = String(e)
    const tail = s.slice(Math.max(s.lastIndexOf(":"), s.lastIndexOf(".")) + 1)
    return qsTr("插件 · %1").arg(tail || s)
}

function bytes(n, formatBytes) {
    return n < 0 ? qsTr("未知大小") : formatBytes(n)
}

function speed(n, formatBytes) {
    return formatBytes(Math.max(0, n)) + "/s"
}

// Time left, as coarse as a person reads it: "40 秒", "2 分", "1 小时 5 分", "3 天 4 小时"; "—" when unknown
function eta(seconds) {
    if (!(seconds >= 0) || !isFinite(seconds)) return "—"
    const s = Math.ceil(seconds)
    if (s < 60) return qsTr("%1 秒").arg(s)
    if (s < 3600) return qsTr("%1 分").arg(Math.ceil(s / 60))
    if (s < 86400) {
        const h = Math.floor(s / 3600), m = Math.floor(s % 3600 / 60)
        return m > 0 ? qsTr("%1 小时 %2 分").arg(h).arg(m) : qsTr("%1 小时").arg(h)
    }
    const d = Math.floor(s / 86400), h = Math.floor(s % 86400 / 3600)
    return h > 0 ? qsTr("%1 天 %2 小时").arg(d).arg(h) : qsTr("%1 天").arg(d)
}

// A finish / add time against now: "今天 14:02", "昨天 09:30", "1月3日 14:02", "2025-12-01"; "" when unknown
function whenText(date, now) {
    if (!date) return ""
    const d = date instanceof Date ? date : new Date(date)
    if (isNaN(d.getTime()) || d.getTime() <= 0) return ""
    const n = now || new Date()
    const pad = v => String(v).padStart(2, "0")
    const hm = pad(d.getHours()) + ":" + pad(d.getMinutes())
    const day = x => new Date(x.getFullYear(), x.getMonth(), x.getDate()).getTime()
    const diff = Math.round((day(n) - day(d)) / 86400000)
    if (diff === 0) return qsTr("今天 %1").arg(hm)
    if (diff === 1) return qsTr("昨天 %1").arg(hm)
    if (d.getFullYear() === n.getFullYear()) return qsTr("%1月%2日 %3").arg(d.getMonth() + 1).arg(d.getDate()).arg(hm)
    return d.getFullYear() + "-" + pad(d.getMonth() + 1) + "-" + pad(d.getDate())
}

// Where a task came from, for its row: the site's host ("releases.ubuntu.com"), 磁力链接, 种子文件, or ""
function sourceHost(source) {
    const s = String(source || "").trim()
    if (!s) return ""
    if (/^magnet:/i.test(s)) return qsTr("磁力链接")
    const m = /^[a-z][a-z0-9+.-]*:\/\/(?:[^@\/?#]*@)?([^:\/?#]+)/i.exec(s)
    if (m) return m[1].replace(/^www\./i, "").toLowerCase()
    if (/\.torrent$/i.test(s)) return qsTr("种子文件")
    return ""
}

function fileIcon(path) {
    const ext = (path.split(".").pop() || "").toLowerCase()
    if (["mp4", "mkv", "avi", "mov", "webm", "ts"].indexOf(ext) >= 0) return "file-play"
    if (["mp3", "flac", "wav", "aac", "m4a", "ogg"].indexOf(ext) >= 0) return "file-music"
    if (["srt", "ass", "txt", "nfo", "md"].indexOf(ext) >= 0) return "file-text"
    if (["jpg", "jpeg", "png", "webp", "gif"].indexOf(ext) >= 0) return "file-image"
    if (["zip", "rar", "7z", "gz", "xz", "zst"].indexOf(ext) >= 0) return "file-archive"
    return "file"
}

function queueTitle(name) {
    return name === "default" ? qsTr("默认") : name
}

// Files in a task: the model's fileCount, else the files list; 0 for a single-file task
function fileCount(count, files) {
    if (count !== undefined && count !== null) return count > 1 ? count : 0
    const n = files ? files.length : 0
    return n > 1 ? n : 0
}

// Known size in bytes: the task total, else the sum of known file sizes; -1 when nothing is known
function knownSize(total, files) {
    if (total > 0) return total
    let sum = 0
    for (const f of files || []) if (f.size > 0) sum += f.size
    return sum > 0 ? sum : -1
}

// Row badge: C++ stateLabel wins, except a failed task's "出错: <reason>": the reason has its own line
function rowBadge(state, label) {
    return { text: (state !== "failed" && label) || stateText(state), tone: stateTone(state), dot: state === "downloading" || state === "seeding" }
}

// Whether a progress bar tells the truth: an exact size and bytes on the way or done. totalExact false (some wanted
// file's size still unknown) makes the total a lower bound, so no bar either
function rowHasBar(state, total, done, engine, totalExact) {
    if (!(total > 0) || totalIsEstimate(engine, state) || totalExact === false) return false
    if (state === "downloading" || state === "paused" || state === "verifying") return true
    return (state === "failed" || state === "queued") && done > 0
}

// HLS / DASH totals are extrapolated from the fragments fetched so far until the last one lands
function totalIsEstimate(engine, state) {
    return (engine === "hls" || engine === "dash") && state !== "completed"
}

// Which cell map is byte-true: "segments" (HTTP ranges at their offsets), "levels" (byte-bucketed HTTP cells or
// BT pieces), or "" (nothing fetched yet, unknown size, or HLS / DASH fragments that are not byte ranges)
function cellMapMode(t) {
    if (!t || t.state === "resolving" || t.state === "selecting") return ""
    if (t.engine === "hls" || t.engine === "dash") return ""
    if (t.done === 0) return ""   // not a byte yet: an empty map says nothing
    const segs = t.segments || []
    if (segs.length > 0 && t.total > 0) return "segments"
    if ((t.segmentsLevels || []).length > 0 && (t.engine === "bt" || t.total > 0)) return "levels"
    return ""
}

// A model list role as a plain JS array, reading each element once. QML reads the whole role again on every
// element access of the model's value (files[i]) and makes a new JS object per read, so a row converts its
// list roles once per change and hands the array to every helper below (#26).
function plainList(list) {
    const n = list ? list.length : 0
    const out = new Array(n)
    for (let i = 0; i < n; ++i) out[i] = list[i]
    return out
}

// Segments grouped by their file row in one pass (order kept), so per-file work is O(files + segments),
// not files × segments. keep(s): which segments count.
function segmentsByFile(segs, keep) {
    const out = {}
    const n = segs ? segs.length : 0
    for (let i = 0; i < n; ++i) {
        const s = segs[i]
        if (keep && !keep(s)) continue
        const k = s.file
        if (out[k] === undefined) out[k] = [s]
        else out[k].push(s)
    }
    return out
}

// The row's byte map as segments over the task's bytes, or null when only a plain bar is true.
// Single file: the HTTP ranges as they are. Multi-file: the wanted files laid end to end in their order (the
// engine's task offsets): a file's ranges at taskBegin / taskEnd, a finished file as one done range, an untouched
// file as one pending range. A file with bytes but no ranges (positions unknown) or of unknown size: null.
function rowMapSegments(t) {
    if (!t || !(t.total > 0) || t.engine === "bt" || t.engine === "hls" || t.engine === "dash") return null
    const segs = t.segments || []
    const files = t.files || []
    if (fileCount(t.fileCount, files) === 0)
        return segs.length > 0 ? segs : null
    const out = []
    const byFile = segmentsByFile(segs, s => s.taskBegin >= 0)
    let at = 0
    for (let i = 0; i < files.length; ++i) {
        const f = files[i]
        if (f.wanted === false) continue
        if (!(f.size >= 0)) return null
        const mine = byFile[i] || []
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

// Where one wanted file ends and the next begins, as fractions of the task's bytes (multi-file rows only)
function fileBounds(t) {
    const files = t && t.files || []
    if (fileCount(t && t.fileCount, files) === 0) return []
    const sizes = files.filter(f => f.wanted !== false).map(f => f.size)
    if (sizes.some(v => !(v >= 0))) return []
    const sum = sizes.reduce((a, b) => a + b, 0)
    const out = []
    let at = 0
    for (let i = 0; i + 1 < sizes.length; ++i) { at += sizes[i]; if (sum > 0) out.push(at / sum) }
    return out
}

// Size text: "20 个文件 · 2.8 GB", "1.2 GB / 4.0 GB · 30%", "已下载 12 MB", or "" when nothing is known
function rowSize(t, formatBytes) {
    const n = fileCount(t.fileCount, t.files)
    const size = knownSize(t.total, t.files)
    // totalExact false: some wanted file's size is still unknown, the total is a lower bound
    const approx = t.totalExact === false && t.state !== "completed" && t.state !== "seeding" ? "≈ " : ""
    const files = n > 0 ? qsTr("%1 个文件").arg(n) : ""
    const join = (a, b) => a && b ? a + " · " + b : a || b
    if (t.state === "completed" || t.state === "seeding" || t.state === "selecting" || t.state === "resolving"
        || (t.state === "queued" && !(t.done > 0)))
        return join(files, size > 0 ? approx + formatBytes(size) : "")
    if (totalIsEstimate(t.engine, t.state))
        return join(files, t.done > 0 ? qsTr("已下载 %1").arg(formatBytes(t.done)) : "")
    if (t.total > 0)
        return join(files, formatBytes(Math.max(0, t.done)) + " / " + approx + formatBytes(t.total) + " · "
                    + Math.floor(Math.min(1, t.done / t.total) * 100) + "%")
    if (t.done > 0) return join(files, qsTr("已下载 %1").arg(formatBytes(t.done)))
    return join(files, size > 0 ? approx + formatBytes(size) : "")
}

// A failure a retry cannot fix: the link itself went stale (HTTP 403 / 410, an expired signature)
function linkExpired(error) {
    return /(^|[^0-9])(403|410)([^0-9]|$)|过期|expired|signature/i.test(String(error || ""))
}

// Row actions by state. inline: on a failed row 更换链接… when the link went stale, else 重试 (always shown; no
// 选择文件: every file starts by default); toggle: hover pause / resume (重试 as the minor one beside 更换链接…);
// open: hover open file
function rowActions(state, error, engine) {
    // core relinks single-file tasks only: a BitTorrent or multi-file task has no one link to swap
    // (a site engine such as plugin.quark re-resolves its share itself: no relink either)
    const relink = state === "failed" && engine !== "bt" && engine !== "multi"
        && String(engine || "").indexOf("plugin.") !== 0 && linkExpired(error)
    const inline = relink ? { id: "relink", text: qsTr("更换链接…"), icon: "link", kind: "primary" }
        : state === "failed" ? { id: "resume", text: qsTr("重试"), icon: "rotate-ccw", kind: "soft" } : null
    const running = ["queued", "resolving", "downloading", "seeding"].indexOf(state) >= 0
    const toggle = running ? { id: "pause", text: qsTr("暂停"), icon: "pause" }
        : state === "paused" ? { id: "resume", text: qsTr("继续"), icon: "play" }
        : relink ? { id: "resume", text: qsTr("重试"), icon: "rotate-ccw" } : null
    return { inline: inline, toggle: toggle, open: state === "completed" }
}

// Double click / Enter: completed opens the file, a rare undecidable selecting task opens the picker;
// "" leaves it to the details pane
function rowActivate(state) {
    return ({ completed: "open", selecting: "select" })[state] || ""
}

// Status line text on the right, besides the live speed readout
function rowNote(t) {
    // a composite job's own step (转存 / 取直链 / 下载 2/5) says more than the generic line; a failure keeps its error
    if (t.stage && ["completed", "queued", "failed", "selecting"].indexOf(t.state) < 0) return t.stage
    switch (t.state) {
    case "selecting": {
        const n = fileCount(t.fileCount, t.files)
        return n > 0 ? qsTr("无法自动决定下载哪些文件，双击选择") : qsTr("无法自动决定下载内容，双击选择")
    }
    case "resolving": return qsTr("正在解析链接…")
    // the engine's own reason (等待计划 02:00 / 队列已停止 / 等待空位 3/3); no guess without it
    case "queued": return t.waitReason || qsTr("排队中")
    case "verifying": return qsTr("正在校验文件…")
    case "failed": return t.error || qsTr("下载失败")
    case "completed": {
        // 完成时间 · 来源站点; the engine name only when neither is known
        const parts = [whenText(t.finishedAt, t.now), sourceHost(t.source)].filter(s => s)
        return parts.length ? parts.join(" · ") : engineText(t.engine)
    }
    case "downloading":
        if (t.engine === "bt") return qsTr("连接 %1 · 做种 %2").arg(t.connections || 0).arg(t.seeds || 0)
        return t.downSpeed > 0 ? "" : qsTr("正在等待数据…")
    case "seeding": return qsTr("连接 %1").arg(t.connections || 0)
    }
    return ""
}

// Whether a task's total is exact bytes: known, not an HLS / DASH extrapolation, not a lower bound
function exactTotal(t) {
    return t.total > 0 && !totalIsEstimate(t.engine, t.state) && t.totalExact !== false
}

// Time until everything downloading is done: the slowest task's own ETA (never total bytes over total speed).
// -1 (hide it) when any downloading task has no exact total or no ETA of its own
function slowestEta(tasks) {
    let most = -1
    for (const t of tasks || []) {
        if (t.state !== "downloading") continue
        if (!exactTotal(t) || !(t.eta >= 0)) return -1
        most = Math.max(most, t.eta)
    }
    return most
}

// The sidebar card's line when nothing moves: paused and failed both wait on the user
function idleText(counts) {
    const stopped = (counts && counts.paused || 0) + (counts && counts.failed || 0)
    return stopped > 0 ? qsTr("空闲 · %1 个已暂停或出错").arg(stopped) : qsTr("空闲")
}

// Setting values come back from the ini store as strings: "false" / "0" are false; nothing stored is the fallback
function settingOn(v, fallback) {
    if (v === undefined || v === null || v === "") return !!fallback
    const s = String(v).trim().toLowerCase()
    return s !== "false" && s !== "0"
}

// Display helpers shared by the pages: state labels and tones, category icons, sizes, speeds, times.
.pragma library

function stateText(s) {
    return ({ queued: qsTr("排队中"), resolving: qsTr("解析中"), selecting: qsTr("待选择文件"),
              downloading: qsTr("下载中"), paused: qsTr("已暂停"), seeding: qsTr("做种中"),
              verifying: qsTr("校验中"), completed: qsTr("已完成"), failed: qsTr("失败") })[s] || s
}

function stateTone(s) {
    return ({ downloading: "brand", resolving: "info", selecting: "warning", seeding: "success",
              verifying: "info", completed: "success", failed: "danger" })[s] || "neutral"
}

function categoryIcon(c) {
    return ({ video: "film", audio: "music", document: "file-text", archive: "file-archive",
              program: "package", torrent: "magnet", other: "file" })[c] || "file"
}

function engineText(e) {
    return ({ http: "HTTP", bt: "BitTorrent", hls: "HLS", dash: "DASH", ftp: "FTP", "plugin.quark": qsTr("夸克网盘") })[e] || e
}

function bytes(n, formatBytes) {
    return n < 0 ? qsTr("未知大小") : formatBytes(n)
}

function speed(n, formatBytes) {
    return formatBytes(Math.max(0, n)) + "/s"
}

function eta(seconds) {
    if (seconds < 0) return "—"
    const s = Math.floor(seconds)
    if (s < 60) return qsTr("%1 秒").arg(s)
    if (s < 3600) return qsTr("%1 分 %2 秒").arg(Math.floor(s / 60)).arg(s % 60)
    if (s < 86400) return qsTr("%1 小时 %2 分").arg(Math.floor(s / 3600)).arg(Math.floor(s % 3600 / 60))
    return qsTr("%1 天").arg(Math.floor(s / 86400))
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

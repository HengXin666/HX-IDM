// F6Url: QUrl::toLocalFile / fromLocalFile for QML. Handles Windows drives (file:///C:/x <-> C:/x), UNC shares
// (file://server/share <-> //server/share), percent-encoding and non-ASCII names.
//   F6Url.toLocalFile(folderDialog.selectedFolder)  -> "/home/a/下载" | "C:/Users/a/Downloads"
//   F6Url.fromLocalFile("C:\\Users\\a")             -> "file:///C:/Users/a"
// A string that is not a file: url comes back unchanged from toLocalFile.
.pragma library

function toLocalFile(url) {
    const s = String(url === undefined || url === null ? "" : url)
    if (!/^file:/i.test(s)) return s
    let rest = s.slice(5)
    let host = ""
    if (rest.indexOf("//") === 0) {
        rest = rest.slice(2)
        const slash = rest.indexOf("/")
        host = slash < 0 ? rest : rest.slice(0, slash)
        rest = slash < 0 ? "" : rest.slice(slash)
    }
    rest = rest.split("#")[0].split("?")[0]
    let path
    try { path = decodeURIComponent(rest) } catch (e) { path = rest }
    if (/^\/[A-Za-z]:(\/|$)/.test(path)) path = path.slice(1)
    if (host !== "" && host.toLowerCase() !== "localhost") path = "//" + host + path
    return path
}

function fromLocalFile(path) {
    let p = String(path === undefined || path === null ? "" : path).trim()
    if (p === "") return ""
    if (/^file:/i.test(p)) return p
    p = p.replace(/\\/g, "/")
    let host = ""
    if (p.indexOf("//") === 0) {
        p = p.slice(2)
        const slash = p.indexOf("/")
        host = slash < 0 ? p : p.slice(0, slash)
        p = slash < 0 ? "/" : p.slice(slash)
    } else if (/^[A-Za-z]:/.test(p)) {
        p = "/" + p
    } else if (p[0] !== "/") {
        p = "/" + p
    }
    const enc = p.split("/").map((seg, i) => i === 1 && /^[A-Za-z]:$/.test(seg) ? seg : encodeURIComponent(seg)).join("/")
    return "file://" + host + enc
}

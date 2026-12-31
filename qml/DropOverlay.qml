// DropOverlay: drop links, .torrent files or text anywhere on the window to open the new-download dialog.
// An HxUi DropZone; local files arrive as paths, everything else as the url or text it was.
import QtQuick
import HxUi

DropZone {
    id: area
    signal linksDropped(string text)
    property bool forced: false        // the screenshot run shows the overlay without a drag
    highlighted: forced
    subtitle: qsTr("链接、文本或 .torrent 文件")

    onDropped: (urls, text) => {
        const lines = urls && urls.length ? urls.map(u => {
            const s = String(u)
            return s.indexOf("file://") === 0 ? decodeURIComponent(s.slice(7)) : s
        }) : [text]
        area.linksDropped(lines.join("\n"))
    }
}

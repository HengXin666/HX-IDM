// DropOverlay: drop links, .torrent files or text anywhere on the window to open the new-download dialog.
// An HxUi DropZone; local files arrive as paths (F6Url, so C:/… on Windows), everything else as the url or text it was.
import QtQuick
import HxUi
import "F6Url.js" as F6Url

DropZone {
    id: area
    signal linksDropped(string text)
    property bool forced: false        // the screenshot run shows the overlay without a drag
    highlighted: forced
    title: qsTr("松开以新建下载")
    subtitle: qsTr("链接、文本或 .torrent 文件，可一次拖入多个")

    function linesOf(urls, text) {
        return urls && urls.length ? urls.map(u => F6Url.toLocalFile(u)) : [text]
    }
    onDropped: (urls, text) => area.linksDropped(linesOf(urls, text).join("\n"))
}

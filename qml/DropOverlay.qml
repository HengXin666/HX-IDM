// DropOverlay: drop links, .torrent files or text anywhere on the window to open the new-download dialog.
// TODO(W6): switch to DropZone
import QtQuick
import HxUi

DropArea {
    id: area
    signal linksDropped(string text)
    property bool forced: false        // the screenshot run shows the overlay without a drag
    keys: ["text/uri-list", "text/plain"]

    onDropped: drop => {
        const lines = drop.hasUrls ? drop.urls.map(u => {
            const s = u.toString()
            return s.indexOf("file://") === 0 ? decodeURIComponent(s.slice(7)) : s
        }) : [drop.text]
        area.linksDropped(lines.join("\n"))
        drop.acceptProposedAction()
    }

    Rectangle {
        anchors.fill: parent
        anchors.margins: Theme.space4
        visible: area.containsDrag || area.forced
        radius: Theme.radiusXl
        color: Theme.background
        opacity: 0.94
        border.color: Theme.brand
        border.width: 2

        Column {
            anchors.centerIn: parent
            spacing: Theme.space3
            Rectangle {
                anchors.horizontalCenter: parent.horizontalCenter
                width: 64; height: 64
                radius: Theme.radiusFull
                color: Theme.brandSoft
                Icon { anchors.centerIn: parent; name: "download"; size: 30; color: Theme.brand }
            }
            Text {
                anchors.horizontalCenter: parent.horizontalCenter
                text: qsTr("松开以添加下载")
                color: Theme.foreground
                font.pixelSize: Theme.fontTitle
                font.weight: Font.DemiBold
            }
            Text {
                anchors.horizontalCenter: parent.horizontalCenter
                text: qsTr("链接、文本或 .torrent 文件")
                color: Theme.mutedForeground
                font.pixelSize: Theme.fontSmall
            }
        }
    }
}

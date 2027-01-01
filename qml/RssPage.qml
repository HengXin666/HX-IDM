// RssPage: RSS subscriptions over app.rss (src/rss RssService): add a feed with include / exclude filters, see its
// items, refresh, download the matching ones. The first fetch of a feed only records history (FluxDown parity).
// In --demo there is no feed service and the page explains the feature instead.
import QtQuick
import QtQuick.Layouts
import HxUi

Page {
    id: page
    signal newRequested()
    title: qsTr("RSS 订阅")
    subtitle: qsTr("按规则自动下载新剧集和新发布")
    property string currentId: ""
    readonly property var feeds: app.rss.feeds
    readonly property var current: feeds.find(f => f.id === currentId) || feeds[0] || null
    readonly property var items: current ? (app.rss.feeds, app.rss.items(current.id)) : []

    actions: [
        Button { visible: app.rss.available; iconName: "refresh-cw"; text: qsTr("全部刷新"); onClicked: app.rss.refresh("") }
    ]

    EmptyState {
        Layout.fillWidth: true
        Layout.topMargin: Theme.space8
        visible: !app.rss.available
        iconName: "radar"
        title: qsTr("还没有订阅")
        text: qsTr("订阅源会按过滤规则把新条目加入下载队列, 剧集自动归入同一分组")
        actionText: qsTr("粘贴条目链接下载")
        actionIcon: "plus"
        onAction: page.newRequested()
    }

    Card {
        Layout.fillWidth: true
        visible: app.rss.available
        title: qsTr("添加订阅")
        subtitle: qsTr("第一次抓取只记录已有条目; 之后出现且符合规则的新条目自动下载")
        GridLayout {
            Layout.fillWidth: true
            columns: 2
            columnSpacing: Theme.space3
            rowSpacing: Theme.space2
            TextField { id: urlField; Layout.fillWidth: true; Layout.columnSpan: 2; placeholderText: qsTr("订阅地址 https://…/feed.xml") }
            TextField { id: nameField; Layout.fillWidth: true; placeholderText: qsTr("名称 (可选)") }
            TextField { id: includeField; Layout.fillWidth: true; placeholderText: qsTr("包含 (正则, 可选)") }
            TextField { id: excludeField; Layout.fillWidth: true; placeholderText: qsTr("排除 (正则, 可选)") }
            RowLayout {
                Layout.fillWidth: true
                ToggleSwitch { id: autoSwitch; checked: true }
                Text { Layout.fillWidth: true; text: qsTr("自动下载"); color: Theme.foreground; font.pixelSize: Theme.fontSmall }
                Button {
                    kind: "primary"; iconName: "plus"; text: qsTr("订阅")
                    enabled: urlField.text.trim() !== ""
                    onClicked: {
                        const id = app.rss.addFeed(urlField.text, nameField.text, includeField.text, excludeField.text,
                                                   app.setting("download/dir"), autoSwitch.checked)
                        if (id) { page.currentId = id; urlField.text = ""; nameField.text = "" }
                    }
                }
            }
        }
    }

    Card {
        Layout.fillWidth: true
        visible: app.rss.available && page.feeds.length > 0
        title: qsTr("订阅源")
        Repeater {
            model: page.feeds
            SettingRow {
                required property var modelData
                Layout.fillWidth: true
                divider: true
                iconName: modelData.error ? "triangle-alert" : "radar"
                title: modelData.name + (page.current && page.current.id === modelData.id ? "  ·  " + qsTr("查看中") : "")
                text: modelData.error ? modelData.error
                      : qsTr("%1 个条目").arg(modelData.count) + (modelData.include ? " · " + qsTr("包含 %1").arg(modelData.include) : "")
                        + (modelData.autoDownload ? " · " + qsTr("自动下载") : "")
                Button { size: "sm"; kind: "ghost"; text: qsTr("查看"); onClicked: page.currentId = modelData.id }
                Button { size: "sm"; kind: "ghost"; text: qsTr("下载符合的"); onClicked: app.rss.downloadEligible(modelData.id) }
                IconButton { iconName: "refresh-cw"; size: 28; tip: qsTr("刷新"); onClicked: app.rss.refresh(modelData.id) }
                IconButton { iconName: "trash-2"; size: 28; tip: qsTr("删除订阅"); onClicked: app.rss.removeFeed(modelData.id) }
            }
        }
    }

    Card {
        Layout.fillWidth: true
        visible: app.rss.available && !!page.current
        title: page.current ? page.current.name : ""
        subtitle: page.items.length ? qsTr("最新在前; 灰色条目不符合过滤规则") : qsTr("还没有抓到条目")
        Repeater {
            model: page.items.slice(0, 100)
            SettingRow {
                required property var modelData
                Layout.fillWidth: true
                divider: true
                iconName: modelData.downloaded ? "check" : modelData.eligible ? "circle-dot" : "minus"
                title: modelData.title
                text: (modelData.size > 0 ? HxUtil.formatBytes(modelData.size) : qsTr("未知大小"))
                      + (modelData.published ? " · " + Qt.formatDateTime(modelData.published, "yyyy-MM-dd HH:mm") : "")
                opacity: modelData.eligible || modelData.downloaded ? 1 : 0.55
                Button {
                    size: "sm"; kind: "ghost"
                    text: modelData.downloaded ? qsTr("已下载") : qsTr("下载")
                    enabled: !modelData.downloaded
                    onClicked: app.rss.downloadItem(page.current.id, modelData.guid)
                }
            }
        }
    }
}

// RssPage: RSS subscriptions. The feed engine (src/rss) has no TaskManager contract yet, so this page only
// explains the feature and offers the way in that works today: pasting an item link as a download.
import QtQuick
import QtQuick.Layouts
import HxUi

Page {
    signal newRequested()
    title: qsTr("RSS 订阅")
    subtitle: qsTr("按规则自动下载新剧集和新发布")
    EmptyState {
        Layout.fillWidth: true
        Layout.topMargin: Theme.space8
        iconName: "radar"
        title: qsTr("还没有订阅")
        text: qsTr("订阅源会按过滤规则把新条目加入下载队列, 剧集自动归入同一分组")
        actionText: qsTr("粘贴条目链接下载")
        actionIcon: "plus"
        onAction: newRequested()
    }
}

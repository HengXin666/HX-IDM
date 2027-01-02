// BrowserPage (浏览器): the pages open in the user's Firefox (app.browser, src/app/BrowserModel) on the left; for the
// chosen tab, or every tab, what it offers to download with a switch per item. Nothing starts by itself: 下载所选
// adds the checked items as tasks. Each row says when it is already a task, already in the download folder, or
// found in another tab too; 全选 skips those.
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import HxUi
import "Fmt.js" as Fmt

Page {
    id: page
    title: qsTr("浏览器")
    subtitle: qsTr("Firefox 里打开的网页 · 用它的登录状态识别可下载的内容，勾选后才下载")
    scrollable: false

    readonly property var model: app.browser
    property string currentTab: ""        // "" = every tab
    readonly property var tabs: model.tabs
    readonly property var current: tabs.find(t => t.url === currentTab) || null
    readonly property var rows: model.items
        .filter(i => currentTab === "" || i.tab === currentTab)
        .map(i => Object.assign({}, i, {
            iconName: i.kind === "netdisk" ? "cloud" : i.kind === "magnet" ? "magnet"
                    : i.kind === "site" || i.kind === "sitepage" ? "globe" : Fmt.fileIcon(i.fileName || i.title),
            sizeText: i.size > 0 ? HxUtil.formatBytes(i.size) : "—"
        }))
    readonly property int rowsChecked: rows.filter(r => r.checked).length
    readonly property bool anyLoading: tabs.some(t => t.state === "loading")
    // url -> title, once per tab change (a row's second line names its tab)
    readonly property var tabTitles: {
        const m = {}
        for (const t of tabs) m[t.url] = t.title
        return m
    }
    function discoverCurrent() { model.discover(currentTab === "" ? [] : [currentTab]) }

    Component.onCompleted: if (model.available) model.refreshTabs()
    onVisibleChanged: if (visible && model.available && tabs.length === 0) model.refreshTabs()

    Connections {
        target: page.model
        function onAdded(count) {
            if (count > 0 && Window.window && Window.window.toast)
                Window.window.toast(qsTr("已加入下载 %1 项").arg(count), "success")
        }
    }

    actions: [
        Button { visible: page.model.available; iconName: "refresh-cw"; text: qsTr("刷新标签页")
                 loading: page.model.loadingTabs; onClicked: page.model.refreshTabs() },
        Button { visible: page.model.available && page.tabs.length > 0; kind: "primary"; iconName: "search"
                 text: page.currentTab === "" ? qsTr("识别全部 %1 页").arg(page.tabs.length) : qsTr("识别此页")
                 loading: page.anyLoading; onClicked: page.discoverCurrent() }
    ]

    EmptyState {
        Layout.fillWidth: true
        Layout.maximumWidth: Number.POSITIVE_INFINITY
        Layout.topMargin: Theme.space8
        visible: !page.model.available || (page.tabs.length === 0 && !page.model.loadingTabs)
        iconName: "globe"
        title: !page.model.available ? qsTr("没有浏览器会话") : qsTr("没找到打开的网页")
        text: page.model.note
        actionText: page.model.available ? qsTr("再找一次") : ""
        actionIcon: "refresh-cw"
        onAction: page.model.refreshTabs()
    }
    Item { Layout.fillHeight: true; visible: !page.model.available || page.tabs.length === 0 }

    RowLayout {
        visible: page.model.available && page.tabs.length > 0
        Layout.fillWidth: true
        Layout.fillHeight: true
        spacing: Theme.space4

        Card {
            Layout.preferredWidth: 300
            Layout.maximumWidth: 300
            Layout.fillHeight: true
            fillContent: true
            padding: Theme.space2
            spacing: 2
            title: qsTr("标签页 · %1").arg(page.tabs.length)
            SidebarItem {
                text: qsTr("全部标签页")
                iconName: "layers"
                count: page.model.itemCount
                selected: page.currentTab === ""
                onClicked: page.currentTab = ""
            }
            // indexed like the item list: a tab's state or count changing updates its row instead of making every
            // row again (a new JS array as the model resets the view)
            ListView {
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                model: page.tabs.length
                spacing: 2
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar {}
                delegate: SidebarItem {
                    required property int index
                    readonly property var modelData: page.tabs[index] || ({})
                    width: ListView.view.width
                    text: modelData.title
                    iconName: modelData.state === "loading" ? "loader-circle" : modelData.needsLogin ? "lock"
                            : modelData.state === "error" ? "triangle-alert" : modelData.active ? "circle-dot" : "globe"
                    count: modelData.state === "done" || modelData.count > 0 ? modelData.count : -1
                    badge: modelData.needsLogin ? qsTr("需登录") : modelData.state === "error" ? qsTr("出错") : ""
                    badgeTone: modelData.needsLogin ? "warning" : "danger"
                    selected: page.currentTab === modelData.url
                    onClicked: page.currentTab = modelData.url
                }
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: Theme.space3

            Card {
                Layout.fillWidth: true
                title: page.current ? page.current.title : qsTr("全部标签页")
                subtitle: page.current ? page.current.url
                                       : qsTr("识别过的网页 %1 / %2").arg(page.tabs.filter(t => t.state === "done" || t.state === "error").length)
                                                                  .arg(page.tabs.length)
                actions: [
                    Button { size: "sm"; kind: "ghost"; iconName: "search"; visible: !!page.current
                             text: page.current && page.current.state ? qsTr("重新识别") : qsTr("识别")
                             loading: !!page.current && page.current.state === "loading"
                             onClicked: page.model.discover([page.currentTab]) }
                ]
                Flow {
                    Layout.fillWidth: true
                    spacing: Theme.space2
                    visible: !!page.current && page.current.state === "done"
                    Badge { text: page.current && page.current.sentCookie ? qsTr("带登录状态") : qsTr("没有这个网站的 Cookie")
                            tone: page.current && page.current.sentCookie ? "success" : "neutral"; iconName: "key" }
                }
                Banner {
                    Layout.fillWidth: true
                    visible: !!page.current && !!page.current.error
                    tone: page.current && page.current.needsLogin ? "warning" : "error"
                    title: page.current && page.current.needsLogin ? qsTr("需要登录") : qsTr("识别失败")
                    text: page.current ? (page.current.needsLogin ? qsTr("在 Firefox 里登录这个网站后重新识别。") + "\n" : "")
                                         + page.current.error : ""
                    actionText: qsTr("重新识别")
                    onAction: page.model.discover([page.currentTab])
                }
            }

            RowLayout {
                Layout.fillWidth: true
                visible: page.rows.length > 0
                Text {
                    Layout.fillWidth: true
                    text: qsTr("%1 项 · 已勾选 %2").arg(page.rows.length).arg(page.rowsChecked)
                    color: Theme.mutedForeground
                    font.pixelSize: Theme.fontSmall
                }
                Button { size: "sm"; kind: "ghost"; text: qsTr("全选新的"); onClicked: page.model.checkAll(page.currentTab, true) }
                Button { size: "sm"; kind: "ghost"; text: qsTr("全不选"); onClicked: page.model.checkAll(page.currentTab, false) }
                Button {
                    size: "sm"; kind: "primary"; iconName: "download"
                    enabled: page.model.checkedCount > 0
                    text: qsTr("下载所选 %1 项").arg(page.model.checkedCount)
                    onClicked: page.model.downloadChecked("")
                }
            }

            ListView {
                id: itemList
                Layout.fillWidth: true
                Layout.fillHeight: true
                visible: page.rows.length > 0
                clip: true
                model: page.rows.length
                spacing: 2
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar {}
                delegate: Item {
                    id: row
                    required property int index
                    readonly property var item: page.rows[index] || ({})
                    readonly property bool done: item.status && item.status !== "new"
                    width: ListView.view.width
                    height: 44
                    HoverHandler { id: rowHover }
                    Rectangle { anchors.fill: parent; radius: Theme.radiusSm; color: Theme.hover; visible: rowHover.hovered }
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: Theme.space2
                        anchors.rightMargin: Theme.space2
                        spacing: Theme.space3
                        ToggleSwitch {
                            checked: !!row.item.checked
                            onToggled: page.model.setChecked(row.item.key, checked)
                        }
                        Icon { name: row.item.iconName || "file"; size: 16; color: row.done ? Theme.textFaint : Theme.mutedForeground }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 0
                            Text {
                                Layout.fillWidth: true
                                text: row.item.title || ""
                                color: row.done ? Theme.textFaint : Theme.foreground
                                font.pixelSize: Theme.fontSmall
                                elide: Text.ElideMiddle
                            }
                            Text {
                                Layout.fillWidth: true
                                text: (page.currentTab === "" ? (page.tabTitles[row.item.tab] || "") + " · " : "") + (row.item.url || "")
                                color: Theme.textFaint
                                font.pixelSize: Theme.fontSmall
                                elide: Text.ElideMiddle
                            }
                        }
                        Badge { visible: !!row.item.code; text: qsTr("提取码 %1").arg(row.item.code || ""); tone: "info" }
                        Badge { text: row.item.kindText || ""; tone: row.item.kind === "site" ? "brand" : "neutral" }
                        Badge { visible: row.done; text: row.item.statusText || ""
                                tone: row.item.status === "dup" ? "warning" : "success"; iconName: "check" }
                        Text {
                            Layout.preferredWidth: 76
                            horizontalAlignment: Text.AlignRight
                            text: row.item.sizeText || ""
                            color: Theme.mutedForeground
                            font.pixelSize: Theme.fontSmall
                            font.features: { "tnum": 1 }
                        }
                    }
                }
            }

            EmptyState {
                Layout.fillWidth: true
                Layout.maximumWidth: Number.POSITIVE_INFINITY
                Layout.topMargin: Theme.space6
                visible: page.rows.length === 0
                iconName: page.anyLoading ? "loader-circle" : "search"
                title: page.anyLoading ? qsTr("正在识别…")
                     : page.current && page.current.state === "done" ? qsTr("这一页没找到可下载的内容")
                     : qsTr("还没识别")
                text: page.anyLoading ? "" : qsTr("识别会带着 Firefox 的登录状态读取网页，找出文件链接、视频、网盘分享和站点插件能解析的内容")
            }
            Item { Layout.fillHeight: true; visible: page.rows.length === 0 }
        }
    }
}

// RssPage: RSS subscriptions over app.rss (src/rss RssService), FluxDown-style: feed list on the left, the chosen
// feed's items on the right (double click / Enter downloads), add in a dialog. The first fetch of a feed only
// records what is already there; later items that pass the filters download by themselves.
// Without a feed service (--demo) the page says so instead of pretending to be empty, with no action: nothing on
// this page works there. newRequested stays for Main.qml and is no longer emitted here.
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import HxUi

Page {
    id: page
    signal newRequested()
    title: qsTr("RSS 订阅")
    subtitle: qsTr("按规则自动下载新剧集和新发布")
    scrollable: false

    property string currentId: ""
    property string busyId: ""          // "" idle, "*" every feed, else one feed; cleared by the service's answer
    property int itemFilter: 0          // 0 all, 1 matching, 2 downloaded
    readonly property var feeds: app.rss.feeds
    readonly property var current: feeds.find(f => f.id === currentId) || feeds[0] || null
    readonly property var allItems: current ? (app.rss.feeds, app.rss.items(current.id)) : []
    readonly property int eligibleCount: allItems.filter(i => i.eligible && !i.downloaded).length
    readonly property var rows: allItems
        .filter(i => itemFilter === 0 || (itemFilter === 1 ? i.eligible : i.downloaded))
        .slice(0, 500)
        .map(i => Object.assign({}, i, {
            iconName: i.downloaded ? "circle-check" : i.eligible ? "download" : "minus",
            dim: !i.eligible && !i.downloaded,
            sizeText: i.size > 0 ? HxUtil.formatBytes(i.size) : "—",
            dateText: i.published ? Qt.formatDateTime(i.published, "yyyy-MM-dd") : "—",
            stateText: i.downloaded ? qsTr("已下载") : i.eligible ? qsTr("符合规则") : qsTr("已过滤")
        }))

    function refresh(id) { busyId = id === "" ? "*" : id; busyTimer.restart(); app.rss.refresh(id) }
    function fetchedText(f) {
        if (!f || !f.lastFetch || isNaN(new Date(f.lastFetch).getTime())) return qsTr("还没抓取过")
        return qsTr("上次抓取 %1").arg(Qt.formatDateTime(f.lastFetch, "MM-dd HH:mm"))
    }
    function downloadRows(indices) {
        let n = 0
        for (const i of indices)
            if (!rows[i].downloaded && app.rss.downloadItem(current.id, rows[i].guid)) ++n
        if (n > 0) Window.window && Window.window.toast && Window.window.toast(qsTr("已加入下载 %1 项").arg(n), "success")
    }

    Connections {
        target: app.rss
        function onChanged() { page.busyId = "" }
        function onFetchFailed(feedId, message) { page.busyId = "" }
    }
    Timer { id: busyTimer; interval: 30000; onTriggered: page.busyId = "" }

    actions: [
        Button { visible: app.rss.available && page.feeds.length > 0; iconName: "refresh-cw"; text: qsTr("全部刷新")
                 loading: page.busyId === "*"; onClicked: if (page.busyId === "") page.refresh("") },
        Button { visible: app.rss.available; kind: "primary"; iconName: "plus"; text: qsTr("添加订阅")
                 onClicked: addDialog.openFresh() }
    ]

    EmptyState {
        Layout.fillWidth: true
        // its hint caps the layout's own maximum width at 360: lift it, or the state sits at the left edge
        Layout.maximumWidth: Number.POSITIVE_INFINITY
        Layout.topMargin: Theme.space8
        visible: !app.rss.available
        iconName: "radar"
        title: qsTr("演示模式没有订阅服务")
        text: qsTr("正常启动 HX-IDM（不带 --demo）后可以添加 RSS 订阅：新条目按包含、排除规则自动下载，剧集归入同一分组")
    }

    EmptyState {
        Layout.fillWidth: true
        // its hint caps the layout's own maximum width at 360: lift it, or the state sits at the left edge
        Layout.maximumWidth: Number.POSITIVE_INFINITY
        Layout.topMargin: Theme.space8
        visible: app.rss.available && page.feeds.length === 0
        iconName: "radar"
        title: qsTr("还没有订阅")
        text: qsTr("添加番剧、播客或发布页的 RSS 地址；第一次只记录已有条目，之后出现的新条目符合规则就自动下载")
        actionText: qsTr("添加订阅")
        actionIcon: "plus"
        onAction: addDialog.openFresh()
    }

    // the empty states take their height only: this keeps the header at the top like the other pages
    Item { Layout.fillHeight: true; visible: !app.rss.available || page.feeds.length === 0 }

    RowLayout {
        visible: app.rss.available && page.feeds.length > 0
        Layout.fillWidth: true
        Layout.fillHeight: true
        spacing: Theme.space4

        Card {
            Layout.preferredWidth: 260
            Layout.maximumWidth: 260
            Layout.fillWidth: false
            Layout.fillHeight: true
            fillContent: true
            padding: Theme.space2
            spacing: 2
            title: qsTr("订阅源 · %1").arg(page.feeds.length)
            Repeater {
                model: page.feeds
                SidebarItem {
                    required property var modelData
                    text: modelData.name
                    iconName: modelData.error ? "triangle-alert" : "radar"
                    count: modelData.error ? -1 : modelData.count
                    badge: modelData.error ? qsTr("出错") : ""
                    badgeTone: "danger"
                    selected: !!page.current && page.current.id === modelData.id
                    onClicked: page.currentId = modelData.id
                }
            }
            Item { Layout.fillHeight: true }
        }

        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: Theme.space3

            Card {
                Layout.fillWidth: true
                title: page.current ? page.current.name : ""
                subtitle: page.current ? page.current.url : ""
                actions: [
                    Button { size: "sm"; kind: "ghost"; iconName: "refresh-cw"; text: qsTr("刷新")
                             loading: !!page.current && (page.busyId === page.current.id || page.busyId === "*")
                             onClicked: if (page.busyId === "") page.refresh(page.current.id) },
                    Button { size: "sm"; kind: "soft"; iconName: "download"
                             text: qsTr("下载符合的 %1 项").arg(page.eligibleCount); visible: page.eligibleCount > 0
                             onClicked: app.rss.downloadEligible(page.current.id) },
                    IconButton { iconName: "trash-2"; size: 28; kind: "danger"; tip: qsTr("删除订阅"); onClicked: removeConfirm.open() }
                ]
                Flow {
                    Layout.fillWidth: true
                    spacing: Theme.space2
                    Badge { text: page.fetchedText(page.current); iconName: "clock" }
                    Badge { text: page.current && page.current.autoDownload ? qsTr("自动下载") : qsTr("只手动下载")
                            tone: page.current && page.current.autoDownload ? "success" : "neutral" }
                    Badge { visible: !!page.current && !!page.current.include; tone: "info"
                            text: qsTr("包含 %1").arg(page.current ? page.current.include : "") }
                    Badge { visible: !!page.current && !!page.current.exclude; tone: "warning"
                            text: qsTr("排除 %1").arg(page.current ? page.current.exclude : "") }
                    Badge { visible: !!page.current && !!page.current.saveDir; iconName: "folder"
                            text: page.current ? page.current.saveDir : "" }
                }
                Banner {
                    Layout.fillWidth: true
                    visible: !!page.current && !!page.current.error
                    tone: "error"
                    title: qsTr("抓取失败")
                    text: page.current ? page.current.error : ""
                    actionText: qsTr("重试")
                    onAction: page.refresh(page.current.id)
                }
            }

            RowLayout {
                Layout.fillWidth: true
                SegmentedControl {
                    size: "sm"
                    model: [qsTr("全部 %1").arg(page.allItems.length),
                            qsTr("符合规则 %1").arg(page.allItems.filter(i => i.eligible).length),
                            qsTr("已下载 %1").arg(page.allItems.filter(i => i.downloaded).length)]
                    currentIndex: page.itemFilter
                    onActivated: i => page.itemFilter = i
                }
                Item { Layout.fillWidth: true }
                Button {
                    size: "sm"; iconName: "download"
                    visible: itemList.selectionCount > 0
                    text: qsTr("下载选中 %1 项").arg(itemList.selectionCount)
                    onClicked: page.downloadRows(itemList.selection)
                }
            }

            DetailList {
                id: itemList
                Layout.fillWidth: true
                Layout.fillHeight: true
                visible: page.rows.length > 0
                model: page.rows
                titleRole: "title"
                titleTitle: qsTr("条目（双击下载）")
                keyRole: "guid"
                columns: [{ role: "sizeText", title: qsTr("大小"), width: 90, align: "right" },
                          { role: "dateText", title: qsTr("发布日期"), width: 100 },
                          { role: "stateText", title: qsTr("状态"), width: 80 }]
                onActivated: i => page.downloadRows([i])
            }
            EmptyState {
                Layout.fillWidth: true
                Layout.maximumWidth: Number.POSITIVE_INFINITY
                Layout.topMargin: Theme.space6
                visible: page.rows.length === 0
                iconName: page.allItems.length ? "funnel" : "inbox"
                title: page.allItems.length ? qsTr("这个分类下没有条目") : qsTr("还没有抓到条目")
                text: page.allItems.length ? "" : qsTr("刷新后出现；地址错误时上方会显示原因")
            }
            Item { Layout.fillHeight: true; visible: page.rows.length === 0 }
        }
    }

    ConfirmDialog {
        id: removeConfirm
        title: qsTr("删除订阅「%1」？").arg(page.current ? page.current.name : "")
        text: qsTr("已下载的文件和任务保留，只是不再抓取新条目")
        confirmText: qsTr("删除")
        danger: true
        onAccepted: { app.rss.removeFeed(page.current.id); page.currentId = "" }
    }

    Dialog {
        id: addDialog
        title: qsTr("添加订阅")
        text: qsTr("第一次只记录已有条目；之后出现且符合规则的新条目自动下载")
        iconName: "radar"
        dialogWidth: 520
        property bool addFailed: false
        readonly property bool urlOk: /^(https?|ftp|file):\/\/\S+/.test(urlField.text.trim())
        function openFresh() {
            for (const f of [urlField, nameField, includeField, excludeField]) f.text = ""
            dirField.text = String(app.setting("download/dir"))
            autoSwitch.checked = true
            addFailed = false
            open()
            urlField.forceActiveFocus()
        }
        function submit() {
            if (!urlOk) return
            const id = app.rss.addFeed(urlField.text, nameField.text, includeField.text, excludeField.text,
                                       dirField.text.trim(), autoSwitch.checked)
            if (id) { page.currentId = id; page.busyId = id; busyTimer.restart(); close() }
            else addFailed = true
        }

        TextField { id: urlField; Layout.fillWidth: true; iconName: "link"; placeholderText: qsTr("订阅地址 https://…/feed.xml")
                    error: addDialog.addFailed || (text.trim() !== "" && !addDialog.urlOk)
                    onTextChanged: addDialog.addFailed = false; onAccepted: addDialog.submit() }
        TextField { id: nameField; Layout.fillWidth: true; placeholderText: qsTr("名称（留空则用网站名）") }
        RowLayout {
            Layout.fillWidth: true
            TextField { id: includeField; Layout.fillWidth: true; placeholderText: qsTr("包含（正则，如 1080p）") }
            TextField { id: excludeField; Layout.fillWidth: true; placeholderText: qsTr("排除（正则，如 720p|CAM）") }
        }
        TextField {
            id: dirField
            Layout.fillWidth: true
            iconName: "folder"
            placeholderText: qsTr("保存目录")
            IconButton { iconName: "folder-open"; size: 24; iconSize: 14; tip: qsTr("选择文件夹"); focusPolicy: Qt.NoFocus
                         onClicked: picker.chooseFolder(qsTr("保存目录"), dirField.text, p => { if (p) dirField.text = p }) }
        }
        SettingRow {
            Layout.fillWidth: true
            title: qsTr("新条目自动下载")
            text: qsTr("关掉则只列出，由你手动挑选")
            ToggleSwitch { id: autoSwitch; checked: true }
        }

        buttons: [
            Button { text: qsTr("取消"); onClicked: addDialog.close() },
            Button { kind: "primary"; iconName: "plus"; text: qsTr("订阅"); enabled: addDialog.urlOk; onClicked: addDialog.submit() }
        ]
    }
}

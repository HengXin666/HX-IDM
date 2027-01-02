// PluginsPanel: the direct-link upstream status card (UpstreamStatusPanel), then one card per plugin: icon, name, what it does (kind), which links it takes over (matches in words),
// enable switch, load error, reload, and its settings form (folded until asked for).
// Optional model roles, shown when the model has them: kind (string or list: resolver / accelerator / hook / engine;
// an empty list shows no badge),
// matches (list of url regexes, empty = every url), icon (Lucide name or image url), error (load error text),
// runtime ("js" / "cpp"); app.plugins.reload(row) when the model has it.
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import HxUi

ColumnLayout {
    id: panel
    spacing: Theme.space3

    readonly property var kindNames: ({ resolver: qsTr("解析链接"), accelerator: qsTr("加速下载"),
                                        hook: qsTr("任务钩子"), engine: qsTr("下载协议") })
    readonly property var kindIcons: ({ resolver: "link", accelerator: "zap", hook: "git-branch", engine: "download" })

    // A model list arrives as a sequence wrapper, not always a JS Array: copy it. A lone string is a one-item list.
    function listOf(v) {
        if (v === undefined || v === null || v === "") return []
        if (typeof v === "string") return [v]
        if (Array.isArray(v)) return v
        if (typeof v === "object" && typeof v.length === "number") return Array.from(v)
        return [String(v)]
    }
    function kindsOf(k) { return listOf(k).map(String).filter(x => x !== "") }

    // url regex list → "qfile.qq.com/q/… 链接；所有 HTTP / FTP 链接"
    function linkWords(patterns) {
        if (patterns === undefined || patterns === null) return ""
        const list = listOf(patterns)
        if (list.length === 0) return qsTr("所有链接")
        const out = []
        for (const p of list) {
            let s = String(p).replace(/^\^/, "")
            let schemes = ["http"]
            const sm = s.match(/^\(?([a-z?|]+)\)?:\/\//)
            if (sm) {
                schemes = sm[1].split("|").map(x => x.replace(/s\?$/, "").replace(/\?/g, ""))
                s = s.slice(sm[0].length)
            }
            s = s.replace(/^\(www\\\.\)\?/, "").replace(/^\(\[\^\/\]\+\\\.\)\?/, "")
            const host = s.match(/^((?:[A-Za-z0-9-]|\\\.)+)/)
            let words
            if (host && host[1].indexOf("\\.") >= 0) {
                const path = s.slice(host[1].length).match(/^\/((?:[A-Za-z0-9_~-]|\\\.|\/)+)/)
                words = host[1].replace(/\\\./g, ".") + (path ? "/" + path[1].replace(/\\\./g, ".") + "…" : "")
                words = qsTr("%1 链接").arg(words)
            } else {
                const names = schemes.filter((x, i) => schemes.indexOf(x) === i).map(x => x.toUpperCase()).join(" / ")
                words = s.indexOf("(?!") === 0 ? qsTr("%1 网页（文件直链除外）").arg(names) : qsTr("所有 %1 链接").arg(names)
            }
            if (out.indexOf(words) < 0) out.push(words)
        }
        return out.join(qsTr("；"))
    }

    UpstreamStatusPanel { Layout.fillWidth: true }

    EmptyState {
        Layout.fillWidth: true
        Layout.topMargin: Theme.space6
        visible: app.plugins.count === 0
        iconName: "plug"
        title: qsTr("没有插件")
        text: qsTr("把插件文件夹（manifest.json 和 main.js）放进数据目录的 plugins 文件夹，重启后出现在这里")
    }

    Repeater {
        model: app.plugins
        Card {
            id: card
            required property var model
            required property int index
            readonly property var kinds: panel.kindsOf(model.kind)
            readonly property string icon: model.icon ? String(model.icon) : ""
            readonly property bool iconIsImage: /^(file:|qrc:|https?:|\/)/.test(icon)
            readonly property string iconName: icon !== "" && !iconIsImage && Icons.path(icon) !== "" ? icon
                                               : kinds.length ? (panel.kindIcons[kinds[0]] || "plug") : "plug"
            readonly property string error: model.error ? String(model.error) : ""
            readonly property string links: kinds.length === 0 || kinds.indexOf("resolver") >= 0 || kinds.indexOf("accelerator") >= 0
                                            ? panel.linkWords(model.matches) : ""
            readonly property var fields: model.fields || []
            property bool open: false
            Layout.fillWidth: true
            padding: Theme.space4
            spacing: Theme.space3

            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.space3
                Rectangle {
                    Layout.alignment: Qt.AlignTop
                    implicitWidth: 40
                    implicitHeight: 40
                    radius: Theme.radiusLg
                    color: card.error ? Theme.destructiveSoft : card.model.enabled ? Theme.brandSoft : Theme.muted
                    Image {
                        visible: card.iconIsImage
                        anchors.fill: parent
                        anchors.margins: 6
                        source: card.iconIsImage ? (card.icon.charAt(0) === "/" ? "file://" + card.icon : card.icon) : ""
                        sourceSize: Qt.size(56, 56)
                        fillMode: Image.PreserveAspectFit
                    }
                    Icon {
                        visible: !card.iconIsImage
                        anchors.centerIn: parent
                        name: card.error ? "triangle-alert" : card.iconName
                        size: 20
                        color: card.error ? Theme.destructive : card.model.enabled ? Theme.brand : Theme.mutedForeground
                    }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 2
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Theme.space2
                        Text {
                            text: card.model.name
                            color: Theme.foreground
                            font.pixelSize: Theme.fontBody
                            font.weight: Font.DemiBold
                            elide: Text.ElideRight
                            Layout.maximumWidth: 260
                        }
                        Text { text: "v" + card.model.version; color: Theme.textFaint; font.pixelSize: Theme.fontCaption }
                        Repeater {
                            model: card.kinds
                            Badge { required property string modelData; text: panel.kindNames[modelData] || modelData; tone: "info" }
                        }
                        Badge { visible: !!card.model.runtime; text: String(card.model.runtime || "").toUpperCase(); tone: "neutral" }
                        Badge { visible: !card.model.enabled && !card.error; text: qsTr("已停用"); tone: "neutral" }
                        Item { Layout.fillWidth: true }
                    }
                    Text {
                        Layout.fillWidth: true
                        visible: text !== ""
                        text: card.model.description
                        color: Theme.mutedForeground
                        font.pixelSize: Theme.fontSmall
                        wrapMode: Text.Wrap
                    }
                    RowLayout {
                        visible: card.links !== ""
                        Layout.fillWidth: true
                        spacing: Theme.space1
                        Icon { name: "link"; size: 12; color: Theme.textFaint }
                        Text {
                            Layout.fillWidth: true
                            text: qsTr("接管：%1").arg(card.links)
                            color: Theme.textFaint
                            font.pixelSize: Theme.fontCaption
                            elide: Text.ElideRight
                        }
                    }
                    Text {
                        Layout.fillWidth: true
                        text: card.model.pluginId
                        color: Theme.textFaint
                        font.pixelSize: Theme.fontCaption
                        font.family: Theme.fontMono
                    }
                }
                IconButton {
                    Layout.alignment: Qt.AlignTop
                    visible: card.fields.length > 0
                    iconName: "settings"
                    active: card.open
                    tip: card.open ? qsTr("收起设置") : qsTr("插件设置")
                    onClicked: card.open = !card.open
                }
                IconButton {
                    Layout.alignment: Qt.AlignTop
                    visible: app.plugins.canReload()
                    iconName: "refresh-cw"
                    tip: qsTr("重新加载")
                    onClicked: app.plugins.reload(card.index)
                }
                ToggleSwitch {
                    Layout.alignment: Qt.AlignTop
                    Layout.topMargin: Theme.space1
                    checked: card.model.enabled
                    onToggled: app.plugins.setEnabled(card.index, checked)
                }
            }

            Banner {
                Layout.fillWidth: true
                visible: card.error !== ""
                tone: "error"
                title: qsTr("加载失败，插件没有生效")
                text: card.error
                actionText: app.plugins.canReload() ? qsTr("重新加载") : ""
                onAction: app.plugins.reload(card.index)
            }

            // made when the card's settings are first opened
            Loader {
                Layout.fillWidth: true
                active: false
                readonly property bool wanted: card.open && card.fields.length > 0
                onWantedChanged: if (wanted) active = true
                visible: wanted
                sourceComponent: PluginForm {
                    opacity: card.model.enabled ? 1 : 0.6
                    fields: card.fields
                    onEdited: (key, value) => app.plugins.setField(card.index, key, value)
                }
            }
        }
    }
}

// SettingsPage: FluxDown-style settings: section list with a search box on the left, the section's cards on the
// right. Typing in search shows every matching row across sections (nav shows hit counts). Most changes apply
// at once; rows read only at start-up carry a 需重启 badge, and changing one raises a banner with 立即重启
// (app.restart() when the app has it, else 退出 so the user opens it again).
//   section: 0 常规, 1 下载, 2 连接与代理, 3 浏览器集成, 4 插件, 5 关于, 6 外观 (listed second in the nav)
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import HxUi

Page {
    id: page
    title: qsTr("设置")
    subtitle: qsTr("大部分修改即时生效；标有「需重启」的项重启后生效")
    scrollable: false

    property int section: 0
    property alias query: search.text
    readonly property string q: query.trim().toLowerCase()
    readonly property int current: Math.max(0, Math.min(section, sections.length - 1))
    readonly property var sections: [
        { text: qsTr("常规"), icon: "sliders-horizontal" }, { text: qsTr("下载"), icon: "download" },
        { text: qsTr("连接与代理"), icon: "network" }, { text: qsTr("浏览器集成"), icon: "globe" },
        { text: qsTr("插件"), icon: "plug" }, { text: qsTr("关于"), icon: "info" },
        { text: qsTr("外观"), icon: "palette" }]
    readonly property var navOrder: [0, 6, 1, 2, 3, 4, 5]
    // read once at start-up (wiring.cpp / wiringparts.cpp), so a change needs a restart
    readonly property var restartKeys: ["bt/port", "bt/dht", "download/retries"]
    readonly property var restartNames: ({ "bt/port": qsTr("BT 监听端口"), "bt/dht": qsTr("DHT / PEX / LSD"),
                                           "download/retries": qsTr("失败重试次数") })
    readonly property bool canRestart: typeof app.restart === "function"
    function restartNow() { if (canRestart) app.restart(); else Qt.quit() }
    property var pendingRestart: []
    property string lastSaved: ""

    function shows(words) { return q === "" || words.toLowerCase().indexOf(q) >= 0 }
    function hitsIn(card) {
        let n = 0
        for (let i = 0; i < card.content.length; ++i)
            if (card.content[i].matched === true) ++n
        return n
    }
    function sectionHits(sec) {
        let n = 0
        for (let i = 0; i < cards.children.length; ++i)
            if (cards.children[i].sec === sec) n += cards.children[i].hits || 0
        return n
    }
    function shown(sec, hits) { return q !== "" ? hits > 0 : current === sec }
    function go(sec) { search.clear(); section = sec; content.contentY = 0 }

    Connections {
        target: app
        enabled: page.visible
        function onSettingChanged(key, value) {
            page.lastSaved = key
            savedTimer.restart()
            if (page.restartKeys.indexOf(key) >= 0 && page.pendingRestart.indexOf(key) < 0)
                page.pendingRestart = page.pendingRestart.concat([key])
        }
    }
    Timer { id: savedTimer; interval: 2200 }

    actions: [
        Badge {
            opacity: savedTimer.running ? 1 : 0
            Behavior on opacity { NumberAnimation { duration: Theme.durBase } }
            tone: page.restartKeys.indexOf(page.lastSaved) >= 0 ? "warning" : "success"
            iconName: "check"
            text: page.restartKeys.indexOf(page.lastSaved) >= 0 ? qsTr("已保存 · 重启后生效") : qsTr("已保存并生效")
        }
    ]

    // one settings line; `words` adds search terms that are not in the title or hint
    component SetRow: SettingRow {
        property string words: ""
        readonly property bool matched: page.shows(title + " " + text + " " + words)
        visible: matched
        Layout.fillWidth: true
    }
    component Section: Card {
        property int sec
        readonly property int hits: page.hitsIn(this)
        visible: page.shown(sec, hits)
        Layout.fillWidth: true
    }

    RowLayout {
        Layout.fillWidth: true
        Layout.fillHeight: true
        spacing: Theme.space6

        ColumnLayout {
            Layout.preferredWidth: 200
            Layout.maximumWidth: 200
            Layout.fillWidth: false
            Layout.fillHeight: true
            spacing: Theme.space1
            SearchField {
                id: search
                Layout.fillWidth: true
                Layout.bottomMargin: Theme.space2
                size: "sm"
                placeholderText: qsTr("搜索设置")
                onTextChanged: content.contentY = 0
            }
            Repeater {
                model: page.navOrder
                SidebarItem {
                    required property int modelData
                    readonly property int hits: page.q !== "" ? page.sectionHits(modelData) : -1
                    text: page.sections[modelData].text
                    iconName: page.sections[modelData].icon
                    count: hits > 0 ? hits : -1
                    opacity: hits === 0 ? 0.45 : 1
                    selected: page.q === "" && page.current === modelData
                    onClicked: page.go(modelData)
                }
            }
            Item { Layout.fillHeight: true }
        }

        Page {
            id: content
            Layout.fillWidth: true
            Layout.fillHeight: true
            padding: 0
            maxContentWidth: 820

            Banner {
                objectName: "restartBanner"
                Layout.fillWidth: true
                visible: page.pendingRestart.length > 0
                tone: "warning"
                title: qsTr("重启 HX-IDM 后生效：%1").arg(page.pendingRestart.map(k => page.restartNames[k]).join("、"))
                text: page.canRestart ? qsTr("其余修改已经生效。重启时正在下载的任务会暂停，启动后自动继续")
                                      : qsTr("其余修改已经生效。退出后重新打开 HX-IDM 即可，任务启动后自动继续")
                actionText: page.canRestart ? qsTr("立即重启") : qsTr("立即退出")
                onAction: page.restartNow()
            }

            EmptyState {
                Layout.fillWidth: true
                Layout.topMargin: Theme.space8
                visible: page.q !== "" && page.navOrder.every(s => page.sectionHits(s) === 0)
                iconName: "search"
                title: qsTr("没有匹配「%1」的设置").arg(page.query.trim())
                text: qsTr("换个词试试，比如 端口、限速、目录、托盘")
                actionText: qsTr("清除搜索")
                onAction: search.clear()
            }

            ColumnLayout {
                id: cards
                Layout.fillWidth: true
                spacing: Theme.space4

                // ---- 常规 ----
                Section {
                    sec: 0
                    title: qsTr("启动与窗口")
                    SetRow { title: qsTr("关闭窗口时最小化到托盘"); words: "tray 关闭 退出"
                          text: qsTr("开：下载在后台继续，从托盘或再次运行 hxidm 打开；关：关闭窗口即退出")
                          SettingSwitch { key: "general/closeToTray" } }
                    SetRow { divider: true; title: qsTr("启动时最小化到托盘"); words: "tray 开机"
                          text: qsTr("启动后只在托盘，不弹出主窗口")
                          SettingSwitch { key: "general/startMinimized" } }
                }
                Section {
                    sec: 0
                    title: qsTr("提醒")
                    SetRow { title: qsTr("完成或失败时通知"); words: "notify 通知"; text: qsTr("在屏幕角落弹出桌面通知")
                          SettingSwitch { key: "general/notifyOnComplete" } }
                    SetRow { divider: true; title: qsTr("监视剪贴板"); words: "clipboard 复制 链接"
                          text: qsTr("复制下载链接后提示是否下载")
                          SettingSwitch { key: "general/clipboardWatch" } }
                    SetRow { divider: true; title: qsTr("新建下载时自动粘贴剪贴板中的链接"); words: "clipboard paste 粘贴 新建"
                          text: qsTr("打开新建对话框时，剪贴板里的链接直接填进去")
                          SettingSwitch { key: "general/pasteOnNew" } }
                    SetRow { divider: true; title: qsTr("显示到灵动岛"); words: "island HX-Island"
                          text: qsTr("在 HX-Island 上显示正在传输的任务")
                          SettingSwitch { key: "island/enabled" } }
                    SetRow { divider: true; title: qsTr("完成时在岛上提醒"); words: "island HX-Island 通知"
                          text: qsTr("任务完成时灵动岛短暂展开")
                          SettingSwitch { key: "island/notifyOnComplete" } }
                }
                Section {
                    sec: 6
                    title: qsTr("外观")
                    SetRow {
                        title: qsTr("主题"); words: "theme 深色 浅色 暗色 亮色 dark light"
                        text: qsTr("跟随系统时随系统的深浅色切换")
                        SegmentedControl {
                            readonly property var modes: ["system", "dark", "light"]
                            size: "sm"
                            model: [{ text: qsTr("跟随系统"), icon: "monitor" }, { text: qsTr("深色"), icon: "moon" },
                                    { text: qsTr("浅色"), icon: "sun" }]
                            currentIndex: Math.max(0, modes.indexOf(Theme.mode))
                            onActivated: i => app.setSetting("appearance/theme", modes[i])
                        }
                    }
                    SetRow {
                        divider: true; title: qsTr("主题色"); words: "skin 颜色 强调色 accent"
                        text: qsTr("按钮、选中行和进度条的强调色")
                        SegmentedControl {
                            readonly property var skins: ["default", "indigo", "emerald", "rose", "amber", "zinc"]
                            size: "sm"
                            model: [qsTr("默认"), qsTr("靛青"), qsTr("翠绿"), qsTr("玫瑰"), qsTr("琥珀"), qsTr("锌灰")]
                            currentIndex: Math.max(0, skins.indexOf(Theme.skin))
                            onActivated: i => { Theme.skin = skins[i]; app.setSetting("appearance/skin", skins[i]) }
                        }
                    }
                }

                // ---- 下载 ----
                Section {
                    sec: 1
                    title: qsTr("保存位置")
                    SetRow { title: qsTr("默认保存目录"); words: "dir 文件夹 路径 folder"
                          text: qsTr("新建下载默认存到这里，新建时仍可改")
                          SettingField { key: "download/dir"; folder: true; implicitWidth: 340 } }
                    SetRow { id: byType; divider: true; title: qsTr("按类型分文件夹"); words: "分类 category 整理 移动"
                          text: qsTr("下载完成后按扩展名移入 Video / Music / Documents / Archives / Programs / Images / Torrents 子文件夹")
                          SettingSwitch { id: byTypeSwitch; key: "hooks/moveByCategory" } }
                    SetRow { divider: true; visible: matched && byTypeSwitch.checked; title: qsTr("分类文件夹的位置")
                          words: "分类 category 目录"
                          text: qsTr("留空则放在各任务自己的保存目录下")
                          SettingField { key: "hooks/categoryRoot"; folder: true; implicitWidth: 340
                                         placeholderText: qsTr("与保存目录相同") } }
                }
                Section {
                    sec: 1
                    title: qsTr("任务")
                    SetRow {
                        title: qsTr("每个任务的连接数"); words: "线程 分段 connections threads"
                        text: qsTr("HTTP 任务的分段数；慢的分段会被拆开，由其他连接接手。服务器限制连接数时调低")
                        SegmentedControl {
                            readonly property var choices: [1, 4, 8, 16, 32]
                            size: "sm"
                            model: choices.map(String)
                            currentIndex: Math.max(0, choices.indexOf(Number(app.setting("download/connections"))))
                            onActivated: i => app.setSetting("download/connections", choices[i])
                        }
                    }
                    SetRow { divider: true; title: qsTr("失败重试次数"); words: "retry 重试"
                          text: qsTr("网络出错后自动重试，每次间隔加倍")
                          Badge { text: qsTr("需重启"); tone: "warning" }
                          SettingField { key: "download/retries"; numeric: true; maximum: 100 } }
                }
                QueueSettings {
                    readonly property int sec: 1
                    readonly property int hits: page.shows(title + " " + subtitle + " 队列 计划 定时 时间 星期 同时下载 并发") ? 1 : 0
                    Layout.fillWidth: true
                    visible: page.shown(sec, hits)
                }
                Section {
                    sec: 1
                    title: qsTr("完成后")
                    SetRow { title: qsTr("流媒体合并为 MP4"); words: "hls dash ffmpeg remux m3u8"
                          text: qsTr("HLS / DASH 下完用 ffmpeg 封装成一个 .mp4（系统里装有 ffmpeg 时）")
                          SettingSwitch { key: "hooks/remux" } }
                    SetRow { divider: true; title: qsTr("完成后运行命令"); words: "command 脚本 hook"
                          text: qsTr("{path}、{name}、{dir} 会换成文件路径、文件名、目录；不经过 shell，含空格的参数用双引号括起来")
                          SettingField { key: "hooks/command"; implicitWidth: 340; placeholderText: qsTr("例如 notify-send 完成 {name}") } }
                    SetRow { divider: true; title: qsTr("Webhook 地址"); words: "webhook 推送 回调 http"
                          text: qsTr("每个任务事件都 POST 一份 JSON 到这里；留空则不推送")
                          SettingField { key: "hooks/webhookUrl"; implicitWidth: 340; placeholderText: "https://…" } }
                    SetRow { divider: true; title: qsTr("Webhook 签名密钥"); words: "webhook secret 签名"
                          text: qsTr("设置后请求头带 sha256=<HMAC> 签名，接收方可以校验")
                          SettingField { key: "hooks/webhookSecret"; echoMode: TextInput.Password; implicitWidth: 240 } }
                }

                // ---- 连接与代理 ----
                Section {
                    sec: 2
                    title: qsTr("速度")
                    SetRow { title: qsTr("下载限速（KB/s）"); words: "limit 限速 带宽 speed"; text: qsTr("所有任务合计；0 表示不限速")
                          SettingField { key: "download/limitDown"; numeric: true } }
                    SetRow { divider: true; title: qsTr("上传限速（KB/s）"); words: "limit 限速 带宽 做种 upload"
                          text: qsTr("BT 做种也受此限制；0 表示不限速")
                          SettingField { key: "download/limitUp"; numeric: true } }
                }
                Section {
                    sec: 2
                    title: qsTr("BitTorrent")
                    SetRow { title: qsTr("监听端口"); words: "bt port 端口 upnp"
                          text: qsTr("1–65535，通过 UPnP / NAT-PMP 自动映射")
                          Badge { text: qsTr("需重启"); tone: "warning" }
                          SettingField { key: "bt/port"; numeric: true; minimum: 1; maximum: 65535 } }
                    SetRow { divider: true; title: qsTr("DHT / PEX / LSD"); words: "bt dht pex lsd tracker 节点"
                          text: qsTr("没有 Tracker 时靠它们找到其他用户")
                          Badge { text: qsTr("需重启"); tone: "warning" }
                          SettingSwitch { key: "bt/dht" } }
                    SetRow { divider: true; title: qsTr("做种比例"); words: "bt seed ratio 分享率"
                          text: qsTr("上传量达到下载量的这个倍数后停止做种；0 表示下载完成后不做种")
                          SettingField { key: "bt/seedRatio"; numeric: true; decimal: true } }
                    SetRow { divider: true; title: qsTr("最长做种时间（分钟）"); words: "bt seed 做种 时间"
                          text: qsTr("与做种比例先到者为准；对之后开始的任务生效")
                          SettingField { key: "bt/seedMinutes"; numeric: true } }
                }
                Section {
                    sec: 2
                    title: qsTr("代理")
                    SetRow { words: "proxy socks http 代理"
                          iconName: "info"
                          title: qsTr("直接连接")
                          text: qsTr("HX-IDM 还没有代理设置，HTTP、BT 和插件请求都直接连接。需要代理时，可以用系统级的透明代理（TUN 模式）") }
                }

                // ---- 浏览器集成 ----
                Section {
                    id: ext
                    sec: 3
                    title: qsTr("浏览器扩展")
                    subtitle: qsTr("Chrome、Edge、Firefox：接管浏览器下载，右键「用 HX-IDM 下载」，嗅探网页里的视频")
                    readonly property bool windows: Qt.platform.os === "windows"
                    // the host manifest needs an absolute path: app.executablePath when the app has it, else argv[0]
                    readonly property string exe: app.executablePath ? app.executablePath
                        : Qt.application.arguments.length ? Qt.application.arguments[0] : "hxidm"
                    readonly property string extId: extIdField.text.trim() !== "" ? extIdField.text.trim() : qsTr("<扩展 ID>")
                    readonly property string command: windows
                        ? "powershell -ExecutionPolicy Bypass -File browser\\native\\install-host.ps1 -Exe \"" + exe + "\" -ExtensionId " + extId
                        : "sh browser/native/install-host.sh \"" + exe + "\" " + extId
                    SetRow { iconName: "package"; words: "extension 扩展 chrome edge firefox 安装 加载"
                          title: qsTr("第 1 步：在浏览器里加载扩展")
                          text: qsTr("Chrome / Edge：打开下面的扩展页，打开右上角「开发者模式」，点「加载已解压的扩展程序」，选择 HX-IDM 源码里的 browser 文件夹。Firefox：打开 about:debugging，点「临时载入附加组件」，选择 browser/manifest.json") }
                    KeyValueRow { Layout.fillWidth: true; visible: page.q === ""; key: qsTr("Chrome 扩展页")
                                  value: "chrome://extensions"; mono: true; copyable: true }
                    KeyValueRow { Layout.fillWidth: true; visible: page.q === ""; key: qsTr("Edge 扩展页")
                                  value: "edge://extensions"; mono: true; copyable: true }
                    SetRow { divider: true; iconName: "terminal"; words: "extension native host 扩展 本机 注册 命令"
                          title: qsTr("第 2 步：注册本机通道（推荐）")
                          text: qsTr("把扩展页里 HX-IDM 扩展的 ID 填到右边，在 HX-IDM 源码目录里运行下面的命令。注册后，扩展不需要令牌也能把下载交给 HX-IDM")
                          TextField { id: extIdField; size: "sm"; implicitWidth: 240; placeholderText: qsTr("扩展 ID，32 个字母") } }
                    KeyValueRow { objectName: "installCommand"; Layout.fillWidth: true; visible: page.q === ""
                                  key: ext.windows ? qsTr("PowerShell") : qsTr("终端"); value: ext.command; mono: true; copyable: true }
                    SetRow { divider: true; iconName: "server"; words: "extension api token 扩展 令牌"
                          title: qsTr("不想注册？改用 API 服务")
                          text: qsTr("打开下面的「启用 API 服务」，在扩展的选项页填入 API 地址和访问令牌，再点「测试连接」") }
                }
                Section {
                    sec: 3
                    title: qsTr("API 服务")
                    subtitle: qsTr("REST /api/v1、aria2 兼容的 /jsonrpc 和 MCP /mcp，只监听本机")
                    SetRow { title: qsTr("启用 API 服务"); words: "api rest aria2 rpc mcp"
                          text: qsTr("浏览器扩展、aria2 客户端和 AI 工具通过它添加和管理任务")
                          SettingSwitch { id: apiOn; key: "api/enabled" } }
                    SetRow { divider: true; title: qsTr("端口"); words: "api port 端口"; text: qsTr("1024–65535，修改后服务立即换到新端口")
                          SettingField { id: apiPort; key: "api/port"; numeric: true; minimum: 1024; maximum: 65535 } }
                    SetRow {
                        divider: true; title: qsTr("访问令牌"); words: "api token 令牌 密钥"
                        text: qsTr("请求头 Authorization: Bearer <令牌>；留空则不校验")
                        SettingField { id: token; key: "api/token"; echoMode: TextInput.Password; implicitWidth: 240 }
                        IconButton {
                            iconName: "refresh-cw"; tip: qsTr("生成新令牌")
                            onClicked: {
                                let s = ""
                                for (let i = 0; i < 32; ++i) s += "0123456789abcdef"[Math.floor(Math.random() * 16)]
                                token.text = s
                                app.setSetting("api/token", s)
                            }
                        }
                    }
                    KeyValueRow { Layout.fillWidth: true; visible: page.q === ""; opacity: apiOn.checked ? 1 : 0.5
                                  key: qsTr("REST"); value: "http://127.0.0.1:" + apiPort.text + "/api/v1"; mono: true; copyable: true }
                    KeyValueRow { Layout.fillWidth: true; visible: page.q === ""; opacity: apiOn.checked ? 1 : 0.5
                                  key: qsTr("aria2 RPC"); value: "http://127.0.0.1:" + apiPort.text + "/jsonrpc"; mono: true; copyable: true }
                    KeyValueRow { Layout.fillWidth: true; visible: page.q === ""; opacity: apiOn.checked ? 1 : 0.5
                                  key: qsTr("MCP"); value: "http://127.0.0.1:" + apiPort.text + "/mcp"; mono: true; copyable: true }
                }

                // ---- 插件 ----
                ColumnLayout {
                    readonly property int sec: 4
                    readonly property int hits: page.shows(qsTr("插件 plugin 解析 加速 钩子 扩展")) ? 1 : 0
                    Layout.fillWidth: true
                    visible: page.shown(sec, hits)
                    spacing: Theme.space2
                    Text {
                        Layout.fillWidth: true
                        text: qsTr("插件负责解析网盘和分享链接、加速下载和任务钩子；关掉的插件不参与新任务，改动立即生效")
                        color: Theme.mutedForeground
                        font.pixelSize: Theme.fontSmall
                        wrapMode: Text.Wrap
                    }
                    PluginsPanel { Layout.fillWidth: true }
                }

                // ---- 关于 ----
                Section {
                    sec: 5
                    title: qsTr("关于 HX-IDM")
                    SetRow { iconName: "package"; words: "about version 版本"
                          title: qsTr("版本 %1").arg(build.full)
                          text: (build.commit ? qsTr("提交 %1%2").arg(build.commit).arg(build.dirty ? qsTr("（含未提交改动）") : "")
                                              : qsTr("没有 git 信息的构建")) + " · "
                                + qsTr("多协议下载管理器：HTTP 多线程、BT / 磁力、HLS / DASH、插件解析网盘")
                          Button { size: "sm"; kind: "outline"; iconName: "external-link"; text: qsTr("项目主页")
                                   onClicked: Qt.openUrlExternally("https://github.com/HengXin666/HX-IDM") } }
                    SetRow { divider: true; iconName: "circle-alert"; words: "bug issue 反馈 问题"
                          title: qsTr("反馈问题"); text: qsTr("附上任务详情里的「日志」页更容易定位")
                          Button { size: "sm"; kind: "outline"; iconName: "external-link"; text: qsTr("提交 Issue")
                                   onClicked: Qt.openUrlExternally("https://github.com/HengXin666/HX-IDM/issues") } }
                }
            }
        }
    }
}

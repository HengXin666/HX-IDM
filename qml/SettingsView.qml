// SettingsView: HX-IDM's settings on HxUi's SettingsPage (section list with search on the left, the section's grouped
// rows on the right; typing shows every matching row across sections). Most changes apply at once; rows read only
// at start-up carry a 需重启 badge, and changing one raises a banner with 立即重启 (app.restart() when the app has
// it, else 退出 so the user opens it again).
//   section: 0 常规, 1 下载, 2 连接与代理, 3 浏览器集成, 4 插件, 5 关于, 6 外观 (listed second)
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import HxUi

Page {
    id: view
    title: qsTr("设置")
    subtitle: qsTr("大部分修改即时生效；标有「需重启」的项重启后生效")
    scrollable: false

    property int section: 0
    property alias query: settings.query
    readonly property string q: query.trim().toLowerCase()
    // the nav order of the sections (SettingsPage lists its children in order); `section` keeps the old ids
    readonly property var navOrder: [0, 6, 1, 2, 3, 4, 5]
    onSectionChanged: { settings.query = ""; settings.currentIndex = Math.max(0, navOrder.indexOf(section)) }
    // read once at start-up (wiring.cpp / wiringparts.cpp), so a change needs a restart
    readonly property var restartKeys: ["bt/port", "bt/dht", "download/retries"]
    readonly property var restartNames: ({ "bt/port": qsTr("BT 监听端口"), "bt/dht": qsTr("DHT / PEX / LSD"),
                                           "download/retries": qsTr("失败重试次数") })
    readonly property bool canRestart: typeof app.restart === "function"
    function restartNow() { if (canRestart) app.restart(); else Qt.quit() }
    // Main.restyle when the window has it (a theme change without per-item colour animations)
    function restyle(change) {
        const w = view.Window.window
        if (w && typeof w.restyle === "function") w.restyle(change)
        else change()
    }
    property var pendingRestart: []
    property string lastSaved: ""

    Connections {
        target: app
        enabled: view.visible
        function onSettingChanged(key, value) {
            view.lastSaved = key
            savedTimer.restart()
            if (view.restartKeys.indexOf(key) >= 0 && view.pendingRestart.indexOf(key) < 0)
                view.pendingRestart = view.pendingRestart.concat([key])
        }
    }
    Timer { id: savedTimer; interval: 2200 }

    actions: [
        Badge {
            opacity: savedTimer.running ? 1 : 0
            Behavior on opacity { NumberAnimation { duration: Theme.durBase } }
            tone: view.restartKeys.indexOf(view.lastSaved) >= 0 ? "warning" : "success"
            iconName: "check"
            text: view.restartKeys.indexOf(view.lastSaved) >= 0 ? qsTr("已保存 · 重启后生效") : qsTr("已保存并生效")
        }
    ]

    // one settings line; SettingsGroup's search also reads `keywords`
    component SetRow: SettingRow {
        property string keywords: ""
        Layout.fillWidth: true
    }
    // a block that is not a row list (the plugin table): found by its keywords, shown whole
    component Block: ColumnLayout {
        property string keywords: ""
        property int count: 1
        function filter(query) {
            const words = (query || "").trim().toLowerCase().split(/\s+/).filter(w => w !== "")
            count = words.every(w => keywords.toLowerCase().indexOf(w) >= 0) ? 1 : 0
            visible = count > 0
            return count
        }
        Layout.fillWidth: true
        spacing: Theme.space2
    }

    Banner {
        objectName: "restartBanner"
        Layout.fillWidth: true
        visible: view.pendingRestart.length > 0
        tone: "warning"
        title: qsTr("重启 HX-IDM 后生效：%1").arg(view.pendingRestart.map(k => view.restartNames[k]).join("、"))
        text: view.canRestart ? qsTr("其余修改已经生效。重启时正在下载的任务会暂停，启动后自动继续")
                              : qsTr("其余修改已经生效。退出后重新打开 HX-IDM 即可，任务启动后自动继续")
        actionText: view.canRestart ? qsTr("立即重启") : qsTr("立即退出")
        onAction: view.restartNow()
    }

    SettingsPage {
        id: settings
        Layout.fillWidth: true
        Layout.fillHeight: true
        maxContentWidth: 820
        searchPlaceholder: qsTr("搜索设置：端口、限速、目录、托盘…")

        SettingsSection {
            title: qsTr("常规")
            iconName: "sliders-horizontal"
            SettingsGroup {
                title: qsTr("启动与窗口")
                SetRow { title: qsTr("关闭窗口时最小化到托盘"); keywords: "tray 关闭 退出"
                      text: qsTr("开：下载在后台继续，从托盘或再次运行 hxidm 打开；关：关闭窗口即退出")
                      SettingSwitch { key: "general/closeToTray" } }
                SetRow { title: qsTr("启动时最小化到托盘"); keywords: "tray 开机"
                      text: qsTr("启动后只在托盘，不弹出主窗口")
                      SettingSwitch { key: "general/startMinimized" } }
            }
            SettingsGroup {
                title: qsTr("提醒")
                SetRow { title: qsTr("完成或失败时通知"); keywords: "notify 通知"; text: qsTr("在屏幕角落弹出桌面通知")
                      SettingSwitch { key: "general/notifyOnComplete" } }
                SetRow { title: qsTr("监视剪贴板"); keywords: "clipboard 复制 链接"
                      text: qsTr("复制下载链接后提示是否下载")
                      SettingSwitch { key: "general/clipboardWatch" } }
                SetRow { title: qsTr("新建下载时自动粘贴剪贴板中的链接"); keywords: "clipboard paste 粘贴 新建"
                      text: qsTr("打开新建对话框时，剪贴板里的链接直接填进去")
                      SettingSwitch { key: "general/pasteOnNew" } }
                SetRow { title: qsTr("显示到灵动岛"); keywords: "island HX-Island"
                      text: qsTr("在 HX-Island 上显示正在传输的任务")
                      SettingSwitch { key: "island/enabled" } }
                SetRow { title: qsTr("完成时在岛上提醒"); keywords: "island HX-Island 通知"
                      text: qsTr("任务完成时灵动岛短暂展开")
                      SettingSwitch { key: "island/notifyOnComplete" } }
            }
        }
        SettingsSection {
            title: qsTr("外观")
            iconName: "palette"
            SettingsGroup {
                title: qsTr("主题")
                SetRow {
                    title: qsTr("主题"); keywords: "theme 深色 浅色 暗色 亮色 dark light"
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
                    title: qsTr("主题色"); keywords: "skin 颜色 强调色 accent"
                    text: qsTr("按钮、选中行和进度条的强调色")
                    SegmentedControl {
                        readonly property var skins: ["default", "indigo", "emerald", "rose", "amber", "zinc"]
                        size: "sm"
                        model: [qsTr("默认"), qsTr("靛青"), qsTr("翠绿"), qsTr("玫瑰"), qsTr("琥珀"), qsTr("锌灰")]
                        currentIndex: Math.max(0, skins.indexOf(Theme.skin))
                        onActivated: i => { view.restyle(() => Theme.skin = skins[i]); app.setSetting("appearance/skin", skins[i]) }
                    }
                }
                SetRow {
                    title: qsTr("界面风格"); keywords: "preset 材质 玻璃 毛玻璃 液态 liquid frosted vetta 风格 外观"
                    text: qsTr("侧栏的材质与整体配色；液态玻璃会打开透镜、融合与弹簧动效")
                    SegmentedControl {
                        readonly property var presets: ["HX", "Frosted", "Liquid Glass", "Vetta"]
                        size: "sm"
                        model: [qsTr("HX"), qsTr("磨砂"), qsTr("液态玻璃"), qsTr("Vetta")]
                        currentIndex: presets.indexOf(Theme.engine.presetName)
                        onActivated: i => view.restyle(() => Theme.engine.applyPreset(presets[i]))
                    }
                }
            }
            SettingsGroup {
                title: qsTr("主题编辑")
                description: qsTr("圆角、密度、动效、字体和每个颜色；改动即时生效并保存")
                SetRow {
                    title: qsTr("自定义主题"); keywords: "theme editor 圆角 密度 动效 字体 颜色 分享 radius density motion font"
                    text: editor.expanded ? qsTr("在下面逐项调整；「重置」回到所选风格") : qsTr("展开完整的主题编辑器")
                    Button {
                        size: "sm"; kind: "outline"; iconName: editor.expanded ? "chevron-up" : "sliders-horizontal"
                        text: editor.expanded ? qsTr("收起") : qsTr("编辑")
                        onClicked: editor.expanded = !editor.expanded
                    }
                }
                // built only when opened (the editor is large): nothing of it exists on a normal visit
                Loader {
                    id: editor
                    property bool expanded: false
                    Layout.fillWidth: true
                    active: expanded
                    visible: active
                    sourceComponent: ThemeEditor { showShare: true }
                }
            }
        }
        SettingsSection {
            title: qsTr("下载")
            iconName: "download"
            SettingsGroup {
                title: qsTr("保存位置")
                SetRow { title: qsTr("默认保存目录"); keywords: "dir 文件夹 路径 folder"
                      text: qsTr("新建下载默认存到这里，新建时仍可改")
                      SettingField { key: "download/dir"; folder: true; implicitWidth: 340 } }
                SetRow { id: byType; title: qsTr("按类型分文件夹"); keywords: "分类 category 整理 移动"
                      text: qsTr("下载完成后按扩展名移入 Video / Music / Documents / Archives / Programs / Images / Torrents 子文件夹")
                      SettingSwitch { id: byTypeSwitch; key: "hooks/moveByCategory" } }
                SetRow { enabled: byTypeSwitch.checked; title: qsTr("分类文件夹的位置")
                      keywords: "分类 category 目录"
                      text: qsTr("留空则放在各任务自己的保存目录下")
                      SettingField { key: "hooks/categoryRoot"; folder: true; implicitWidth: 340
                                     placeholderText: qsTr("与保存目录相同") } }
            }
            SettingsGroup {
                title: qsTr("任务")
                SetRow {
                    title: qsTr("每个任务的连接数"); keywords: "线程 分段 connections threads"
                    text: qsTr("HTTP 任务的分段数；慢的分段会被拆开，由其他连接接手。服务器限制连接数时调低")
                    SegmentedControl {
                        readonly property var choices: [1, 4, 8, 16, 32]
                        size: "sm"
                        model: choices.map(String)
                        currentIndex: Math.max(0, choices.indexOf(Number(app.setting("download/connections"))))
                        onActivated: i => app.setSetting("download/connections", choices[i])
                    }
                }
                SetRow { title: qsTr("失败重试次数"); keywords: "retry 重试"
                      text: qsTr("网络出错后自动重试，每次间隔加倍")
                      Badge { text: qsTr("需重启"); tone: "warning" }
                      SettingField { key: "download/retries"; numeric: true; maximum: 100 } }
            }
            QueueSettings {}
            SettingsGroup {
                title: qsTr("完成后")
                SetRow { title: qsTr("流媒体合并为 MP4"); keywords: "hls dash ffmpeg remux m3u8"
                      text: qsTr("HLS / DASH 下完用 ffmpeg 封装成一个 .mp4（系统里装有 ffmpeg 时）")
                      SettingSwitch { key: "hooks/remux" } }
                SetRow { title: qsTr("完成后运行命令"); keywords: "command 脚本 hook"
                      text: qsTr("{path}、{name}、{dir} 会换成文件路径、文件名、目录；不经过 shell，含空格的参数用双引号括起来")
                      SettingField { key: "hooks/command"; implicitWidth: 340; placeholderText: qsTr("例如 notify-send 完成 {name}") } }
                SetRow { title: qsTr("Webhook 地址"); keywords: "webhook 推送 回调 http"
                      text: qsTr("每个任务事件都 POST 一份 JSON 到这里；留空则不推送")
                      SettingField { key: "hooks/webhookUrl"; implicitWidth: 340; placeholderText: "https://…" } }
                SetRow { title: qsTr("Webhook 签名密钥"); keywords: "webhook secret 签名"
                      text: qsTr("设置后请求头带 sha256=<HMAC> 签名，接收方可以校验")
                      SettingField { key: "hooks/webhookSecret"; echoMode: TextInput.Password; implicitWidth: 240 } }
            }
        }
        SettingsSection {
            title: qsTr("连接与代理")
            iconName: "network"
            SettingsGroup {
                title: qsTr("速度")
                SetRow { title: qsTr("下载限速（KB/s）"); keywords: "limit 限速 带宽 speed"; text: qsTr("所有任务合计；0 表示不限速")
                      SettingField { key: "download/limitDown"; numeric: true } }
                SetRow { title: qsTr("上传限速（KB/s）"); keywords: "limit 限速 带宽 做种 upload"
                      text: qsTr("BT 做种也受此限制；0 表示不限速")
                      SettingField { key: "download/limitUp"; numeric: true } }
            }
            SettingsGroup {
                title: qsTr("BitTorrent")
                SetRow { title: qsTr("监听端口"); keywords: "bt port 端口 upnp"
                      text: qsTr("1–65535，通过 UPnP / NAT-PMP 自动映射")
                      Badge { text: qsTr("需重启"); tone: "warning" }
                      SettingField { key: "bt/port"; numeric: true; minimum: 1; maximum: 65535 } }
                SetRow { title: qsTr("DHT / PEX / LSD"); keywords: "bt dht pex lsd tracker 节点"
                      text: qsTr("没有 Tracker 时靠它们找到其他用户")
                      Badge { text: qsTr("需重启"); tone: "warning" }
                      SettingSwitch { key: "bt/dht" } }
                SetRow { title: qsTr("做种比例"); keywords: "bt seed ratio 分享率"
                      text: qsTr("上传量达到下载量的这个倍数后停止做种；0 表示下载完成后不做种")
                      SettingField { key: "bt/seedRatio"; numeric: true; decimal: true } }
                SetRow { title: qsTr("最长做种时间（分钟）"); keywords: "bt seed 做种 时间"
                      text: qsTr("与做种比例先到者为准；对之后开始的任务生效")
                      SettingField { key: "bt/seedMinutes"; numeric: true } }
            }
            SettingsGroup {
                title: qsTr("代理")
                SetRow { keywords: "proxy socks http 代理"
                      iconName: "info"
                      title: qsTr("直接连接")
                      text: qsTr("HX-IDM 还没有代理设置，HTTP、BT 和插件请求都直接连接。需要代理时，可以用系统级的透明代理（TUN 模式）") }
            }
        }
        SettingsSection {
            title: qsTr("浏览器集成")
            iconName: "globe"
            SettingsGroup {
                id: ext
                title: qsTr("浏览器扩展")
                description: qsTr("Chrome、Edge、Firefox：接管浏览器下载，右键「用 HX-IDM 下载」，嗅探网页里的视频")
                readonly property bool windows: Qt.platform.os === "windows"
                // the host manifest needs an absolute path: app.executablePath when the app has it, else argv[0]
                readonly property string exe: app.executablePath ? app.executablePath
                    : Qt.application.arguments.length ? Qt.application.arguments[0] : "hxidm"
                readonly property string extId: extIdField.text.trim() !== "" ? extIdField.text.trim() : qsTr("<扩展 ID>")
                readonly property string command: windows
                    ? "powershell -ExecutionPolicy Bypass -File browser\\native\\install-host.ps1 -Exe \"" + exe + "\" -ExtensionId " + extId
                    : "sh browser/native/install-host.sh \"" + exe + "\" " + extId
                SetRow { iconName: "package"; keywords: "extension 扩展 chrome edge firefox 安装 加载"
                      title: qsTr("第 1 步：在浏览器里加载扩展")
                      text: qsTr("Chrome / Edge：打开下面的扩展页，打开右上角「开发者模式」，点「加载已解压的扩展程序」，选择 HX-IDM 源码里的 browser 文件夹。Firefox：打开 about:debugging，点「临时载入附加组件」，选择 browser/manifest.json") }
                KeyValueRow { Layout.fillWidth: true; visible: view.q === ""; key: qsTr("Chrome 扩展页")
                              value: "chrome://extensions"; mono: true; copyable: true }
                KeyValueRow { Layout.fillWidth: true; visible: view.q === ""; key: qsTr("Edge 扩展页")
                              value: "edge://extensions"; mono: true; copyable: true }
                SetRow { iconName: "terminal"; keywords: "extension native host 扩展 本机 注册 命令"
                      title: qsTr("第 2 步：注册本机通道（推荐）")
                      text: qsTr("把扩展页里 HX-IDM 扩展的 ID 填到右边，在 HX-IDM 源码目录里运行下面的命令。注册后，扩展不需要令牌也能把下载交给 HX-IDM")
                      TextField { id: extIdField; size: "sm"; implicitWidth: 240; placeholderText: qsTr("扩展 ID，32 个字母") } }
                KeyValueRow { objectName: "installCommand"; Layout.fillWidth: true; visible: view.q === ""
                              key: ext.windows ? qsTr("PowerShell") : qsTr("终端"); value: ext.command; mono: true; copyable: true }
                SetRow { iconName: "server"; keywords: "extension api token 扩展 令牌"
                      title: qsTr("不想注册？改用 API 服务")
                      text: qsTr("打开下面的「启用 API 服务」，在扩展的选项页填入 API 地址和访问令牌，再点「测试连接」") }
            }
            SettingsGroup {
                title: qsTr("API 服务")
                description: qsTr("REST /api/v1、aria2 兼容的 /jsonrpc 和 MCP /mcp，只监听本机")
                SetRow { title: qsTr("启用 API 服务"); keywords: "api rest aria2 rpc mcp"
                      text: qsTr("浏览器扩展、aria2 客户端和 AI 工具通过它添加和管理任务")
                      SettingSwitch { id: apiOn; key: "api/enabled" } }
                SetRow { title: qsTr("端口"); keywords: "api port 端口"; text: qsTr("1024–65535，修改后服务立即换到新端口")
                      SettingField { id: apiPort; key: "api/port"; numeric: true; minimum: 1024; maximum: 65535 } }
                SetRow {
                    title: qsTr("访问令牌"); keywords: "api token 令牌 密钥"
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
                KeyValueRow { Layout.fillWidth: true; visible: view.q === ""; opacity: apiOn.checked ? 1 : 0.5
                              key: qsTr("REST"); value: "http://127.0.0.1:" + apiPort.text + "/api/v1"; mono: true; copyable: true }
                KeyValueRow { Layout.fillWidth: true; visible: view.q === ""; opacity: apiOn.checked ? 1 : 0.5
                              key: qsTr("aria2 RPC"); value: "http://127.0.0.1:" + apiPort.text + "/jsonrpc"; mono: true; copyable: true }
                KeyValueRow { Layout.fillWidth: true; visible: view.q === ""; opacity: apiOn.checked ? 1 : 0.5
                              key: qsTr("MCP"); value: "http://127.0.0.1:" + apiPort.text + "/mcp"; mono: true; copyable: true }
            }
        }
        SettingsSection {
            title: qsTr("插件")
            iconName: "plug"
            Block {
                id: pluginsBlock
                keywords: qsTr("插件 plugin 解析 加速 钩子 扩展")
                Text {
                    Layout.fillWidth: true
                    text: qsTr("插件负责解析网盘和分享链接、加速下载和任务钩子；关掉的插件不参与新任务，改动立即生效")
                    color: Theme.mutedForeground
                    font.pixelSize: Theme.fontSmall
                    wrapMode: Text.Wrap
                }
                // the plugin cards are made when this section is first opened or searched (the 插件 page has the
                // same panel; building it twice made the first visit to 设置 ~0.8 s slower)
                Loader {
                    id: pluginsHere
                    Layout.fillWidth: true
                    active: false
                    asynchronous: !(view.Window.window && view.Window.window.shooting)
                    sourceComponent: PluginsPanel {}
                    Connections {
                        target: settings
                        function onCurrentIndexChanged() { if (view.navOrder[settings.currentIndex] === 4) pluginsHere.active = true }
                        function onQueryChanged() { if (view.q !== "" && pluginsBlock.count > 0) pluginsHere.active = true }
                    }
                    Component.onCompleted: if (view.navOrder[settings.currentIndex] === 4) active = true
                }
            }
        }
        SettingsSection {
            title: qsTr("关于")
            iconName: "info"
            SettingsGroup {
                title: qsTr("关于 HX-IDM")
                SetRow { iconName: "package"; keywords: "about version 版本"
                      title: qsTr("版本 %1").arg(build.full)
                      text: (build.commit ? qsTr("提交 %1%2").arg(build.commit).arg(build.dirty ? qsTr("（含未提交改动）") : "")
                                          : qsTr("没有 git 信息的构建")) + " · "
                            + qsTr("多协议下载管理器：HTTP 多线程、BT / 磁力、HLS / DASH、插件解析网盘")
                      Button { size: "sm"; kind: "outline"; iconName: "external-link"; text: qsTr("项目主页")
                               onClicked: Qt.openUrlExternally("https://github.com/HengXin666/HX-IDM") } }
                SetRow { iconName: "circle-alert"; keywords: "bug issue 反馈 问题"
                      title: qsTr("反馈问题"); text: qsTr("附上任务详情里的「日志」页更容易定位")
                      Button { size: "sm"; kind: "outline"; iconName: "external-link"; text: qsTr("提交 Issue")
                               onClicked: Qt.openUrlExternally("https://github.com/HengXin666/HX-IDM/issues") } }
            }
        }
    }
}

// SettingsPage: 常规 / 下载 / BT / 队列与计划 / API 服务 / 插件 / 外观, one card per section.
import QtQuick
import QtQuick.Layouts
import HxUi

Page {
    id: page
    title: qsTr("设置")
    subtitle: qsTr("修改即时生效")
    property int section: 0

    TabBar {
        Layout.fillWidth: true
        currentIndex: page.section
        onActivated: i => page.section = i
        model: [{ text: qsTr("常规"), icon: "sliders-horizontal" }, { text: qsTr("下载"), icon: "download" },
                { text: qsTr("BT"), icon: "magnet" }, { text: qsTr("队列与计划"), icon: "clock" },
                { text: qsTr("API 服务"), icon: "server" }, { text: qsTr("插件"), icon: "plug" },
                { text: qsTr("外观"), icon: "palette" }]
    }

    StackLayout {
        Layout.fillWidth: true
        currentIndex: page.section
        Layout.preferredHeight: children[currentIndex] ? children[currentIndex].implicitHeight : 0

        Card {
            title: qsTr("常规")
            SettingRow { Layout.fillWidth: true; title: qsTr("关闭窗口时最小化到托盘")
                         text: qsTr("开: 界面释放, 下载在后台继续, 从托盘或再次运行 hxidm 打开; 关: 关闭窗口即退出")
                         SettingSwitch { key: "general/closeToTray" } }
            SettingRow { Layout.fillWidth: true; divider: true; title: qsTr("启动时最小化到托盘")
                         SettingSwitch { key: "general/startMinimized" } }
            SettingRow { Layout.fillWidth: true; divider: true; title: qsTr("完成或失败时通知"); text: qsTr("在屏幕角落弹出桌面通知")
                         SettingSwitch { key: "general/notifyOnComplete" } }
            SettingRow { Layout.fillWidth: true; divider: true; title: qsTr("监视剪贴板"); text: qsTr("复制链接后提示是否下载")
                         SettingSwitch { key: "general/clipboardWatch" } }
            SettingRow { Layout.fillWidth: true; divider: true; title: qsTr("显示到灵动岛"); text: qsTr("在 HX-Island 上显示正在传输的任务")
                         SettingSwitch { key: "island/enabled" } }
            SettingRow { Layout.fillWidth: true; divider: true; title: qsTr("完成时在岛上提醒")
                         SettingSwitch { key: "island/notifyOnComplete" } }
        }

        Card {
            title: qsTr("下载")
            SettingRow {
                Layout.fillWidth: true
                title: qsTr("默认连接数"); text: qsTr("每个 HTTP 任务的分段数; 慢速分段会被拆分和接管")
                SegmentedControl {
                    readonly property var choices: [1, 4, 8, 16, 32]
                    size: "sm"
                    model: choices.map(String)
                    currentIndex: Math.max(0, choices.indexOf(Number(app.setting("download/connections"))))
                    onActivated: i => app.setSetting("download/connections", choices[i])
                }
            }
            SettingRow { Layout.fillWidth: true; divider: true; title: qsTr("默认保存目录")
                         RowLayout {
                             spacing: Theme.space2
                             SettingField { id: dirSetting; key: "download/dir"; implicitWidth: 320 }
                             Button { size: "sm"; text: qsTr("浏览…"); iconName: "folder-open"
                                      onClicked: picker.chooseFolder(qsTr("默认保存目录"), dirSetting.text, p => {
                                          if (!p) return
                                          dirSetting.text = p
                                          app.setSetting("download/dir", p)
                                      }) }
                         } }
            SettingRow { Layout.fillWidth: true; divider: true; title: qsTr("下载限速 (KB/s)"); text: qsTr("0 为不限速")
                         SettingField { key: "download/limitDown"; numeric: true } }
            SettingRow { Layout.fillWidth: true; divider: true; title: qsTr("上传限速 (KB/s)"); text: qsTr("BT 做种也受此限制")
                         SettingField { key: "download/limitUp"; numeric: true } }
            SettingRow { Layout.fillWidth: true; divider: true; title: qsTr("失败重试次数"); text: qsTr("网络错误按指数退避重试")
                         SettingField { key: "download/retries"; numeric: true } }
        }

        Card {
            title: qsTr("BitTorrent")
            SettingRow { Layout.fillWidth: true; title: qsTr("监听端口"); text: qsTr("UPnP / NAT-PMP 自动映射")
                         SettingField { key: "bt/port"; numeric: true } }
            SettingRow { Layout.fillWidth: true; divider: true; title: qsTr("做种比例"); text: qsTr("上传量达到下载量的倍数后停止做种")
                         SettingField { key: "bt/seedRatio"; numeric: true; decimal: true } }
            SettingRow { Layout.fillWidth: true; divider: true; title: qsTr("最长做种时间 (分钟)")
                         SettingField { key: "bt/seedMinutes"; numeric: true } }
            SettingRow { Layout.fillWidth: true; divider: true; title: qsTr("DHT / PEX / LSD"); text: qsTr("没有 Tracker 时靠它们找节点")
                         SettingSwitch { key: "bt/dht" } }
        }

        QueueSettings {}

        Card {
            title: qsTr("API 服务")
            subtitle: qsTr("REST /api/v1、aria2 兼容 /jsonrpc 和 MCP /mcp, 只监听本机")
            SettingRow { Layout.fillWidth: true; title: qsTr("启用 API 服务")
                         SettingSwitch { id: apiOn; key: "api/enabled" } }
            SettingRow { Layout.fillWidth: true; divider: true; title: qsTr("端口")
                         SettingField { id: apiPort; key: "api/port"; numeric: true } }
            SettingRow {
                Layout.fillWidth: true; divider: true; title: qsTr("访问令牌"); text: qsTr("请求头 Authorization: Bearer <令牌>")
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
            KeyValueRow { Layout.fillWidth: true; key: qsTr("REST"); value: "http://127.0.0.1:" + apiPort.text + "/api/v1"; mono: true; copyable: true }
            KeyValueRow { Layout.fillWidth: true; key: qsTr("aria2 RPC"); value: "http://127.0.0.1:" + apiPort.text + "/jsonrpc"; mono: true; copyable: true }
            KeyValueRow { Layout.fillWidth: true; key: qsTr("MCP"); value: "http://127.0.0.1:" + apiPort.text + "/mcp"; mono: true; copyable: true }
        }

        ColumnLayout {
            spacing: Theme.space4
            PluginsPanel { Layout.fillWidth: true }
        }

        Card {
            title: qsTr("外观")
            SettingRow {
                Layout.fillWidth: true
                title: qsTr("主题")
                SegmentedControl {
                    readonly property var modes: ["system", "dark", "light"]
                    size: "sm"
                    model: [{ text: qsTr("跟随系统"), icon: "monitor" }, { text: qsTr("深色"), icon: "moon" },
                            { text: qsTr("浅色"), icon: "sun" }]
                    currentIndex: Math.max(0, modes.indexOf(Theme.mode))
                    onActivated: i => app.setSetting("appearance/theme", modes[i])
                }
            }
            SettingRow {
                Layout.fillWidth: true; divider: true
                title: qsTr("主题色")
                SegmentedControl {
                    readonly property var skins: ["default", "indigo", "emerald", "rose", "amber", "zinc"]
                    size: "sm"
                    model: [qsTr("默认"), qsTr("靛青"), qsTr("翠绿"), qsTr("玫瑰"), qsTr("琥珀"), qsTr("锌灰")]
                    currentIndex: Math.max(0, skins.indexOf(Theme.skin))
                    onActivated: i => { Theme.skin = skins[i]; app.setSetting("appearance/skin", skins[i]) }
                }
            }
        }
    }
}

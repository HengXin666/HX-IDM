// UpstreamStatusPanel: 解析插件 · 直链上游: every server a plugin needs for direct links and whether it works
// (可用 / 不可用 / 需登录 / 限流 / 未知), with when it was checked and why it failed. Checks run in the background
// at most every 30 minutes while the window is open; 检查 asks now. Third-party parse servers are only asked on 检查.
import QtQuick
import QtQuick.Layouts
import HxUi

Card {
    id: panel
    title: qsTr("解析插件 · 直链上游")
    subtitle: qsTr("窗口打开时每 30 分钟检查一次")
    visible: app.upstreams.count > 0
    actions: [ Button { size: "sm"; kind: "ghost"; iconName: "refresh-cw"; text: qsTr("全部检查")
                        onClicked: app.upstreams.checkAll() } ]

    Repeater {
        model: app.upstreams
        SettingRow {
            id: row
            required property int index
            required property string pluginId
            required property string pluginName
            required property string name
            required property string url
            required property string kindText
            required property bool thirdParty
            required property string stateText
            required property string tone
            required property string detail
            required property bool checking
            Layout.fillWidth: true
            divider: index > 0
            iconName: thirdParty ? "triangle-alert" : "server"
            title: pluginName + " · " + name
            text: kindText + " · " + url + "\n" + detail
            Badge { dot: true; tone: row.tone; text: row.stateText }
            IconButton { iconName: "refresh-cw"; tip: qsTr("检查 %1").arg(row.pluginName); busy: row.checking
                         onClicked: if (!row.checking) app.upstreams.checkPlugin(row.pluginId) }
        }
    }
}

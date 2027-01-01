// PluginsPanel: the direct-link upstream status card, then one card per plugin with its enable switch and a
// settings form generated from its schema.
import QtQuick
import QtQuick.Layouts
import HxUi

ColumnLayout {
    spacing: Theme.space4

    UpstreamStatusPanel { Layout.fillWidth: true }

    EmptyState {
        Layout.fillWidth: true
        visible: app.plugins.count === 0
        iconName: "plug"
        title: qsTr("没有插件")
        text: qsTr("把插件放进数据目录的 plugins 文件夹")
    }

    Repeater {
        model: app.plugins
        Card {
            id: card
            required property int index
            required property string pluginId
            required property string name
            required property string version
            required property string description
            required property bool enabled
            required property var fields
            Layout.fillWidth: true
            title: name
            subtitle: "v" + version + " · " + pluginId
            actions: [ ToggleSwitch { checked: card.enabled; onToggled: app.plugins.setEnabled(card.index, checked) } ]

            Text {
                Layout.fillWidth: true
                text: card.description
                color: Theme.mutedForeground
                font.pixelSize: Theme.fontSmall
                wrapMode: Text.WordWrap
            }
            PluginForm {
                Layout.fillWidth: true
                visible: card.enabled && card.fields.length > 0
                fields: card.fields
                onEdited: (key, value) => app.plugins.setField(card.index, key, value)
            }
        }
    }
}

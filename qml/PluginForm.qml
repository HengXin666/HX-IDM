// PluginForm: settings rows generated from a plugin's schema fields ({ key, title, hint, type, value, options }).
// type: bool → switch, choice → segmented control, number → numeric field, secret → password field, text.
import QtQuick
import QtQuick.Layouts
import HxUi

ColumnLayout {
    id: form
    property var fields: []
    signal edited(string key, var value)
    spacing: 0

    Repeater {
        model: form.fields
        SettingRow {
            id: row
            required property var modelData
            required property int index
            Layout.fillWidth: true
            divider: true
            title: modelData.title
            text: modelData.hint
            ToggleSwitch {
                visible: row.modelData.type === "bool"
                checked: !!row.modelData.value
                onToggled: form.edited(row.modelData.key, checked)
            }
            SegmentedControl {
                visible: row.modelData.type === "choice"
                size: "sm"
                model: row.modelData.options
                currentIndex: Math.max(0, row.modelData.options.indexOf(row.modelData.value))
                onActivated: i => form.edited(row.modelData.key, row.modelData.options[i])
            }
            TextField {
                visible: ["text", "secret", "number"].indexOf(row.modelData.type) >= 0
                size: "sm"
                implicitWidth: row.modelData.type === "number" ? 120 : 240
                horizontalAlignment: row.modelData.type === "number" ? Text.AlignRight : Text.AlignLeft
                echoMode: row.modelData.type === "secret" ? TextInput.Password : TextInput.Normal
                text: row.modelData.value === undefined || row.modelData.value === null ? "" : String(row.modelData.value)
                onEditingFinished: form.edited(row.modelData.key, row.modelData.type === "number" ? Number(text) : text)
            }
        }
    }
}

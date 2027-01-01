// PluginForm: settings rows generated from a plugin's schema fields ({ key, title, hint, type, value, options }).
// type: bool → switch, choice → segmented control, number → numeric field, secret → password field, text,
// json → a multi-line editor under the row (value is JSON text; the raw text is sent back and only when it parses,
// on 保存 or when the editor loses focus; the model turns it into the structure).
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import HxUi

ColumnLayout {
    id: form
    property var fields: []
    signal edited(string key, var value)
    spacing: 0

    // "" when text is valid JSON, else the parser's words
    function jsonError(text) {
        try { JSON.parse(text); return "" } catch (e) { return String(e.message || e) }
    }

    Repeater {
        model: form.fields
        ColumnLayout {
            id: field
            required property var modelData
            required property int index
            readonly property string type: modelData.type
            readonly property bool json: type === "json"
            readonly property string saved: modelData.value === undefined || modelData.value === null ? ""
                                            : String(modelData.value)
            Layout.fillWidth: true
            spacing: Theme.space2

            SettingRow {
                id: row
                Layout.fillWidth: true
                divider: true
                title: field.modelData.title
                text: field.modelData.hint || (field.json ? qsTr("JSON 格式") : "")
                ToggleSwitch {
                    visible: field.type === "bool"
                    checked: field.modelData.value === true || String(field.modelData.value) === "true"
                    onToggled: form.edited(field.modelData.key, checked)
                }
                SegmentedControl {
                    visible: field.type === "choice"
                    size: "sm"
                    model: field.type === "choice" ? field.modelData.options : []
                    currentIndex: Math.max(0, (field.modelData.options || []).indexOf(field.modelData.value))
                    onActivated: i => form.edited(field.modelData.key, field.modelData.options[i])
                }
                TextField {
                    readonly property bool parses: field.type !== "number" || (text !== "" && !isNaN(Number(text)))
                    visible: ["text", "secret", "number"].indexOf(field.type) >= 0
                    size: "sm"
                    implicitWidth: field.type === "number" ? 120 : 240
                    horizontalAlignment: field.type === "number" ? Text.AlignRight : Text.AlignLeft
                    echoMode: field.type === "secret" ? TextInput.Password : TextInput.Normal
                    error: !parses
                    text: field.saved
                    onEditingFinished: {
                        if (!parses || text === field.saved) return
                        form.edited(field.modelData.key, field.type === "number" ? Number(text) : text)
                    }
                }
                Button {
                    visible: field.json
                    size: "sm"
                    kind: "secondary"
                    text: qsTr("保存")
                    enabled: editor.dirty && editor.problem === ""
                    onClicked: editor.save()
                }
            }

            CodeEditor {
                id: editor
                readonly property string problem: field.json ? form.jsonError(text) : ""
                readonly property bool dirty: text !== field.saved
                function save() {
                    if (dirty && problem === "") form.edited(field.modelData.key, text)
                }
                visible: field.json
                Layout.fillWidth: true
                Layout.bottomMargin: problem === "" ? Theme.space3 : 0
                implicitHeight: Math.min(220, Math.max(88, lineH * Math.max(3, textArea.lineCount) + 24))
                text: field.json ? field.saved : ""
                placeholderText: qsTr("[ ]")
                textArea.onActiveFocusChanged: if (!textArea.activeFocus) save()
            }
            Text {
                visible: field.json && editor.problem !== ""
                Layout.fillWidth: true
                Layout.bottomMargin: Theme.space3
                text: qsTr("JSON 格式不对，未保存：%1").arg(editor.problem)
                color: Theme.destructive
                font.pixelSize: Theme.fontCaption
                wrapMode: Text.Wrap
            }
        }
    }
}

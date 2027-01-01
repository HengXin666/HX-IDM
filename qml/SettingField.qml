// SettingField: a TextField bound to one app setting; saved on Enter / blur, numbers as numbers and only in range
// (out of range shows the error state and keeps the old value). Follows the setting when it changes elsewhere.
//   SettingField { key: "bt/port"; numeric: true; minimum: 1; maximum: 65535 }
//   SettingField { key: "download/dir"; folder: true }    // trailing button opens a folder picker (`picker`: portal first)
import QtQuick
import HxUi

TextField {
    id: field
    property string key
    property bool numeric: false
    property bool decimal: false
    property real minimum: 0
    property real maximum: decimal ? 1000 : 1000000000
    property bool folder: false
    readonly property bool valid: !numeric || (text !== "" && Number(text) >= minimum && Number(text) <= maximum)

    function load() { text = String(app.setting(key)) }
    function save() {
        if (!valid) return
        const v = numeric ? Number(text) : text.trim()
        if (String(v) !== String(app.setting(key))) app.setSetting(key, v)
    }

    size: "sm"
    implicitWidth: numeric ? 120 : 280
    horizontalAlignment: numeric ? Text.AlignRight : Text.AlignLeft
    validator: numeric ? (decimal ? decimalCheck : integerCheck) : null
    error: !valid
    Component.onCompleted: load()
    onEditingFinished: save()
    Keys.onEscapePressed: event => { load(); event.accepted = false }

    Connections {
        target: app
        function onSettingChanged(key, value) {
            if (key === field.key && !field.activeFocus) field.text = String(value)
        }
    }
    IntValidator { id: integerCheck; bottom: 0; top: 1000000000 }
    DoubleValidator { id: decimalCheck; bottom: 0; top: 1000; decimals: 2; notation: DoubleValidator.StandardNotation }

    IconButton {
        visible: field.folder
        iconName: "folder-open"
        size: 24
        iconSize: 14
        tip: qsTr("选择文件夹")
        focusPolicy: Qt.NoFocus
        onClicked: picker.chooseFolder(qsTr("选择文件夹"), field.text, p => {
            if (!p) return
            field.text = p
            field.save()
        })
    }
}

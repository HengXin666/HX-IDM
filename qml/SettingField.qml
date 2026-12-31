// SettingField: a TextField bound to one app setting; numbers are checked and saved as numbers on Enter / blur.
//   SettingField { key: "bt/port"; numeric: true; implicitWidth: 120 }
import QtQuick
import HxUi

TextField {
    id: field
    property string key
    property bool numeric: false
    property bool decimal: false
    size: "sm"
    implicitWidth: numeric ? 120 : 280
    horizontalAlignment: numeric ? Text.AlignRight : Text.AlignLeft
    validator: numeric ? (decimal ? decimalCheck : integerCheck) : null
    text: String(app.setting(key))
    onEditingFinished: app.setSetting(key, numeric ? Number(text) : text)
    IntValidator { id: integerCheck; bottom: 0; top: 1000000000 }
    DoubleValidator { id: decimalCheck; bottom: 0; top: 1000; decimals: 2 }
}

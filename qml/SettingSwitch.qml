// SettingSwitch: a ToggleSwitch bound to one boolean app setting; follows the setting when it changes elsewhere.
// QSettings' ini store reads booleans back as "true" / "false" strings, so both forms count.
import QtQuick
import HxUi

ToggleSwitch {
    id: sw
    property string key
    function on(v) { return v === true || String(v) === "true" || v === 1 }
    checked: on(app.setting(key))
    onToggled: app.setSetting(key, checked)
    Connections {
        target: app
        function onSettingChanged(key, value) { if (key === sw.key) sw.checked = sw.on(value) }
    }
}

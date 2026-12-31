// SettingSwitch: a ToggleSwitch bound to one boolean app setting.
import QtQuick
import HxUi

ToggleSwitch {
    property string key
    checked: !!app.setting(key)
    onToggled: app.setSetting(key, checked)
}

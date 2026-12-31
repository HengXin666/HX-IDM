// RemoveDialog: confirm removing tasks, optionally with their downloaded files.
import QtQuick
import QtQuick.Controls.Basic as B
import QtQuick.Layouts
import HxUi

ConfirmDialog {
    id: dlg
    parent: B.Overlay.overlay
    property var ids: []
    signal removed(int count)
    function ask(list) { ids = list; deleteFiles.checked = false; open() }

    title: ids.length > 1 ? qsTr("删除 %1 个任务?").arg(ids.length) : qsTr("删除任务?")
    text: qsTr("任务会从列表移除; 未完成的临时数据一并清理")
    confirmText: qsTr("删除")
    danger: true
    onAccepted: { app.remove(ids, deleteFiles.checked); dlg.removed(ids.length) }

    SettingRow {
        Layout.fillWidth: true
        title: qsTr("同时删除已下载的文件")
        ToggleSwitch { id: deleteFiles }
    }
}

// TaskActionDialog: asks for a task action's fields (提取码, 项目名称, 解压密码 …) and runs it through the app.
// An action without fields runs at once. Actions come from app.taskActions(id) (the task's engine offers them).
//   TaskActionDialog { id: actions }   actions.openFor(taskId, action)
import QtQuick
import QtQuick.Controls.Basic as B
import QtQuick.Layouts
import HxUi

Dialog {
    id: dlg
    parent: B.Overlay.overlay
    dialogWidth: 460
    iconName: "plug"
    property var taskId: 0
    property var action: ({})
    property var values: ({})

    function openFor(id, a) {
        taskId = id
        action = a
        title = a.label
        text = a.hint || ""
        const v = {}
        for (const f of (a.fields || [])) v[f.key] = f.value || ""
        values = v
        if ((a.fields || []).length === 0) {
            app.runTaskAction(id, a.id, {})
            return
        }
        open()
    }
    function submit() {
        app.runTaskAction(taskId, action.id, values)
        close()
    }

    Repeater {
        model: dlg.action.fields || []
        ColumnLayout {
            id: fieldBox
            required property var modelData
            required property int index
            Layout.fillWidth: true
            spacing: Theme.space1
            Text { text: fieldBox.modelData.title; color: Theme.mutedForeground; font.pixelSize: Theme.fontSmall }
            TextField {
                Layout.fillWidth: true
                text: fieldBox.modelData.value || ""
                echoMode: fieldBox.modelData.secret ? TextInput.Password : TextInput.Normal
                Component.onCompleted: if (fieldBox.index === 0) forceActiveFocus()
                onTextChanged: {
                    const v = Object.assign({}, dlg.values)
                    v[fieldBox.modelData.key] = text
                    dlg.values = v
                }
                onAccepted: dlg.submit()
            }
        }
    }

    buttons: [
        Button { text: qsTr("取消"); onClicked: dlg.close() },
        Button { kind: "primary"; text: dlg.action.label || qsTr("确定"); onClicked: dlg.submit() }
    ]
}

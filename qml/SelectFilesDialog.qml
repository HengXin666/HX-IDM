// SelectFilesDialog: the rare task core could not start on its own (state 待选择文件). Every file starts checked,
// so Enter downloads them all; quick picks (仅视频, 跳过小文件) and the tree narrow it down.
import QtQuick
import QtQuick.Controls.Basic as B
import QtQuick.Layouts
import HxUi

Dialog {
    id: dlg
    parent: B.Overlay.overlay
    title: qsTr("选择要下载的文件")
    iconName: "list-tree"
    dialogWidth: 680
    property var taskId: 0
    property var files: []

    function openFor(id) {
        const t = app.tasks.get(id)
        taskId = id
        text = t.name || ""
        files = (t.files || []).map(f => Object.assign({}, f, { wanted: true }))
        open()
        startButton.forceActiveFocus()
    }
    function accept() {
        if (!fileList.wantedFiles.length) return
        app.resolveSelection(dlg.taskId, fileList.wantedIndices())
        dlg.close()
    }

    Shortcut { sequences: ["Return", "Enter"]; enabled: dlg.visible; onActivated: dlg.accept() }

    FileSelectList {
        id: fileList
        Layout.fillWidth: true
        Layout.preferredHeight: Math.min(380, 110 + dlg.files.length * 30)
        files: dlg.files
        onToggled: (index, wanted) => {
            dlg.files = dlg.files.map(f => f.index === index ? Object.assign({}, f, { wanted: wanted }) : f)
        }
    }

    buttons: [
        Button { text: qsTr("取消"); onClicked: dlg.close() },
        Button {
            id: startButton
            kind: "primary"
            iconName: "download"
            text: fileList.wantedFiles.length === dlg.files.length ? qsTr("全部下载 · %1").arg(HxUtil.formatBytes(fileList.wantedSize))
                : qsTr("下载 %1 个文件 · %2").arg(fileList.wantedFiles.length).arg(HxUtil.formatBytes(fileList.wantedSize))
            enabled: fileList.wantedFiles.length > 0
            onClicked: dlg.accept()
        }
    ]
}

// SelectFilesDialog: a torrent / resolver task asks which files to download (state 待选择文件).
import QtQuick
import QtQuick.Controls.Basic as B
import QtQuick.Layouts
import HxUi

Dialog {
    id: dlg
    parent: B.Overlay.overlay
    title: qsTr("选择要下载的文件")
    iconName: "list-tree"
    dialogWidth: 640
    property var taskId: 0
    property var files: []

    function openFor(id) {
        const t = app.tasks.get(id)
        taskId = id
        text = t.name || ""
        files = (t.files || []).map(f => Object.assign({}, f))
        open()
    }

    FileSelectList {
        id: fileList
        Layout.fillWidth: true
        Layout.preferredHeight: Math.min(320, 40 + dlg.files.length * 38)
        files: dlg.files
        onToggled: (index, wanted) => {
            dlg.files = dlg.files.map(f => f.index === index ? Object.assign({}, f, { wanted: wanted }) : f)
        }
    }

    buttons: [
        Button { text: qsTr("取消"); onClicked: dlg.close() },
        Button {
            kind: "primary"
            iconName: "download"
            text: qsTr("开始下载")
            enabled: fileList.wantedFiles.length > 0
            onClicked: { app.resolveSelection(dlg.taskId, fileList.wantedIndices()); dlg.close() }
        }
    ]
}

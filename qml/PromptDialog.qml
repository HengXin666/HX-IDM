// PromptDialog: one-line input with a title and hint (add mirror, export path).
//   PromptDialog { title: "…"; value: "…"; onAccepted: v => … }   dlg.open()
//   browseText: "浏览…" adds a button beside the field that emits browse() (a path picked with `picker`).
import QtQuick
import QtQuick.Controls.Basic as B
import QtQuick.Layouts
import HxUi

Dialog {
    id: dlg
    parent: B.Overlay.overlay
    dialogWidth: 520
    property alias value: field.text
    property alias placeholderText: field.placeholderText
    property string acceptText: qsTr("确定")
    property string browseText: ""
    signal accepted(string value)
    signal browse()

    onOpened: { field.forceActiveFocus(); field.selectAll() }

    RowLayout {
        Layout.fillWidth: true
        spacing: Theme.space2
        TextField {
            id: field
            Layout.fillWidth: true
            onAccepted: if (text.trim() !== "") { dlg.accepted(text.trim()); dlg.close() }
        }
        Button { visible: dlg.browseText !== ""; text: dlg.browseText; iconName: "folder-open"; onClicked: dlg.browse() }
    }

    buttons: [
        Button { text: qsTr("取消"); onClicked: dlg.close() },
        Button { kind: "primary"; text: dlg.acceptText; enabled: field.text.trim() !== ""
                 onClicked: { dlg.accepted(field.text.trim()); dlg.close() } }
    ]
}

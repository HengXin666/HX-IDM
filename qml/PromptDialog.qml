// PromptDialog: one-line input with a title and hint (add mirror, export path).
//   PromptDialog { title: "…"; value: "…"; onAccepted: v => … }   dlg.open()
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
    signal accepted(string value)

    onOpened: { field.forceActiveFocus(); field.selectAll() }

    TextField {
        id: field
        Layout.fillWidth: true
        onAccepted: if (text.trim() !== "") { dlg.accepted(text.trim()); dlg.close() }
    }

    buttons: [
        Button { text: qsTr("取消"); onClicked: dlg.close() },
        Button { kind: "primary"; text: dlg.acceptText; enabled: field.text.trim() !== ""
                 onClicked: { dlg.accepted(field.text.trim()); dlg.close() } }
    ]
}

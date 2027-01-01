// F6TimePicker: pick a time of day. A button showing HH:MM; clicking opens an hour grid and a minute row,
// Up / Down steps it by `step` minutes. picked fires once per change, with the new hour and minute.
//   F6TimePicker { hour: 2; minute: 0; onPicked: (h, m) => save(h, m) }
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic as B
import QtQuick.Layouts
import HxUi

Button {
    id: picker
    property int hour: 0
    property int minute: 0
    property int step: 15
    readonly property var minutes: [0, 10, 15, 20, 30, 40, 45, 50]
    signal picked(int hour, int minute)

    function pad(n) { return (n < 10 ? "0" : "") + n }
    function set(h, m) {
        h = ((h % 24) + 24) % 24
        m = ((m % 60) + 60) % 60
        if (h === hour && m === minute) return
        hour = h
        minute = m
        picked(h, m)
    }
    function stepBy(delta) {
        const t = (((hour * 60 + minute + delta) % 1440) + 1440) % 1440
        set(Math.floor(t / 60), t % 60)
    }

    size: "sm"
    kind: "outline"
    iconName: "clock"
    text: pad(hour) + ":" + pad(minute)
    font.features: { "tnum": 1 }
    onClicked: pop.opened ? pop.close() : pop.open()
    Keys.onUpPressed: stepBy(step)
    Keys.onDownPressed: stepBy(-step)

    B.Popup {
        id: pop
        y: picker.height + Theme.space1
        padding: Theme.space3
        modal: false
        focus: true
        background: PopupSurface { radius: Theme.radiusLg }
        contentItem: ColumnLayout {
            spacing: Theme.space2
            Text { text: qsTr("小时"); color: Theme.mutedForeground; font.pixelSize: Theme.fontCaption }
            GridLayout {
                columns: 6
                rowSpacing: Theme.space1
                columnSpacing: Theme.space1
                Repeater {
                    model: 24
                    Tag {
                        required property int index
                        objectName: "hour" + index
                        Layout.preferredWidth: 40
                        text: picker.pad(index)
                        selected: index === picker.hour
                        onClicked: picker.set(index, picker.minute)
                    }
                }
            }
            Text { text: qsTr("分钟"); color: Theme.mutedForeground; font.pixelSize: Theme.fontCaption }
            Flow {
                Layout.fillWidth: true
                spacing: Theme.space1
                Repeater {
                    model: picker.minutes.indexOf(picker.minute) >= 0 ? picker.minutes
                           : picker.minutes.concat([picker.minute]).sort((a, b) => a - b)
                    Tag {
                        required property int modelData
                        objectName: "minute" + modelData
                        width: 40
                        text: picker.pad(modelData)
                        selected: modelData === picker.minute
                        onClicked: { picker.set(picker.hour, modelData); pop.close() }
                    }
                }
            }
        }
    }
}

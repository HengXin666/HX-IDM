// F6WeekdayPicker: which days of the week, as chips 一 … 日 (Monday first). At least one day stays on.
//   F6WeekdayPicker { days: [1, 2, 3, 4, 5]; onPicked: d => save(d) }    // 0 = 周日 … 6 = 周六, as cron counts
pragma ComponentBehavior: Bound
import QtQuick
import HxUi

Row {
    id: root
    property var days: [0, 1, 2, 3, 4, 5, 6]
    signal picked(var days)
    readonly property var order: [1, 2, 3, 4, 5, 6, 0]
    readonly property var names: [qsTr("日"), qsTr("一"), qsTr("二"), qsTr("三"), qsTr("四"), qsTr("五"), qsTr("六")]

    function toggle(d) {
        const on = days.indexOf(d) >= 0
        if (on && days.length === 1) return
        const next = on ? days.filter(x => x !== d) : days.concat([d])
        days = order.filter(x => next.indexOf(x) >= 0)
        picked(days)
    }

    spacing: 2
    Repeater {
        model: root.order
        Tag {
            required property int modelData
            objectName: "day" + modelData
            width: 30
            text: root.names[modelData]
            selected: root.days.indexOf(modelData) >= 0
            onClicked: root.toggle(modelData)
        }
    }
}

// QueueSettings: each queue's parallel limit and its daily window (start time, stop time, weekdays), plus the
// global 按计划启动和停止 switch. The window is stored as core's cron pair (F6Cron converts); a pair the pickers
// cannot show reads as 自定义 and the first edit replaces it. With the switch off, core parks the pairs and
// every queue runs all day, so the editors are hidden and the rows say so. A SettingsGroup of the 下载 section.
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import HxUi
import "Fmt.js" as Fmt
import "F6Cron.js" as F6Cron

SettingsGroup {
    id: card
    title: qsTr("队列与计划")
    description: qsTr("每个队列同时下载几个任务，以及每天几点开始、几点停止")
    readonly property bool scheduleOn: master.checked
    readonly property int totalActive: app.queues.reduce((s, q) => s + Math.max(1, q.maxActive), 0)

    SettingRow {
        property string keywords: "队列 计划 定时 时间 星期 schedule cron"
        Layout.fillWidth: true
        title: qsTr("按计划启动和停止")
        text: card.scheduleOn ? qsTr("队列只在下面设定的时间段内下载") : qsTr("已关闭：所有队列全天运行，下面的时间段暂不生效")
        SettingSwitch { id: master; key: "queue/scheduleOn" }
    }
    SettingRow {
        property string keywords: "队列 同时下载 并发 queue"
        Layout.fillWidth: true
        iconName: "layers"
        title: qsTr("同时下载的任务")
        text: qsTr("按队列分别计数，%1 个队列合计最多同时 %2 个").arg(app.queues.length).arg(card.totalActive)
    }

    Repeater {
        model: app.queues
        ColumnLayout {
            id: qrow
            required property var modelData
            Layout.fillWidth: true
            spacing: Theme.space2
            readonly property string startCron: modelData.startCron || ""
            readonly property string stopCron: modelData.stopCron || ""
            readonly property bool timed: startCron !== "" || stopCron !== ""
            readonly property var win: F6Cron.windowOf(startCron, stopCron)
            readonly property bool custom: timed && (!win || !win.stop)
            // what the pickers show: the queue's window, or 02:00–07:00 every day to start from
            readonly property var shown: win && win.stop ? win
                : { start: { hour: 2, minute: 0 }, stop: { hour: 7, minute: 0 }, days: [0, 1, 2, 3, 4, 5, 6] }

            function save(maxActive, start, stop) { app.setQueue(modelData.name, maxActive, start, stop) }
            function saveWindow(sh, sm, eh, em, days) {
                const p = F6Cron.pair(sh, sm, eh, em, days)
                save(modelData.maxActive, p[0], p[1])
            }

            SettingRow {
                Layout.fillWidth: true
                divider: true
                iconName: qrow.timed && card.scheduleOn ? "clock" : "list"
                title: Fmt.queueTitle(qrow.modelData.name)
                text: card.scheduleOn ? F6Cron.describe(qrow.startCron, qrow.stopCron) : qsTr("全天运行")
                Text { text: qsTr("同时"); color: Theme.mutedForeground; font.pixelSize: Theme.fontSmall }
                SegmentedControl {
                    size: "sm"
                    model: ["1", "2", "3", "4", "5"]
                    currentIndex: Math.min(4, qrow.modelData.maxActive - 1)
                    onActivated: i => qrow.save(i + 1, qrow.startCron, qrow.stopCron)
                }
            }
            RowLayout {
                objectName: "schedule-" + qrow.modelData.name
                visible: card.scheduleOn
                Layout.fillWidth: true
                Layout.leftMargin: Theme.space6
                Layout.bottomMargin: Theme.space1
                spacing: Theme.space2
                ToggleSwitch {
                    id: timedSwitch
                    objectName: "timed"
                    checked: qrow.timed
                    onToggled: checked ? qrow.saveWindow(2, 0, 7, 0, [0, 1, 2, 3, 4, 5, 6]) : qrow.save(qrow.modelData.maxActive, "", "")
                }
                Text { text: qsTr("定时"); color: Theme.foreground; font.pixelSize: Theme.fontSmall }
                F6TimePicker {
                    objectName: "start"
                    enabled: qrow.timed
                    hour: qrow.shown.start.hour
                    minute: qrow.shown.start.minute
                    onPicked: (h, m) => qrow.saveWindow(h, m, qrow.shown.stop.hour, qrow.shown.stop.minute, qrow.shown.days)
                }
                Text { text: qsTr("至"); color: Theme.mutedForeground; font.pixelSize: Theme.fontSmall }
                F6TimePicker {
                    objectName: "stop"
                    enabled: qrow.timed
                    hour: qrow.shown.stop.hour
                    minute: qrow.shown.stop.minute
                    onPicked: (h, m) => qrow.saveWindow(qrow.shown.start.hour, qrow.shown.start.minute, h, m, qrow.shown.days)
                }
                F6WeekdayPicker {
                    objectName: "days"
                    enabled: qrow.timed
                    opacity: enabled ? 1 : 0.5
                    days: qrow.shown.days
                    onPicked: d => qrow.saveWindow(qrow.shown.start.hour, qrow.shown.start.minute,
                                                   qrow.shown.stop.hour, qrow.shown.stop.minute, d)
                }
                Text {
                    Layout.fillWidth: true
                    visible: qrow.custom
                    text: qsTr("原计划无法用时间表示，修改后会替换它")
                    color: Theme.warning
                    font.pixelSize: Theme.fontCaption
                    elide: Text.ElideRight
                }
                Item { Layout.fillWidth: true; visible: !qrow.custom }
            }
        }
    }
}

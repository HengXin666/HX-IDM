// QueueSettings: each queue's parallel limit and start / stop schedule (cron), plus the global switch.
import QtQuick
import QtQuick.Layouts
import HxUi
import "Fmt.js" as Fmt

Card {
    title: qsTr("队列与计划")
    subtitle: qsTr("每个队列同时下载的任务数; 计划用 cron 表达式, 如 0 2 * * * 为每天 02:00")

    SettingRow { Layout.fillWidth: true; title: qsTr("按计划启动和停止"); text: qsTr("关闭时计划不生效, 队列一直运行")
                 SettingSwitch { key: "queue/scheduleOn" } }

    Repeater {
        model: app.queues
        SettingRow {
            id: qrow
            required property var modelData
            Layout.fillWidth: true
            divider: true
            iconName: modelData.startCron ? "clock" : "list"
            title: Fmt.queueTitle(modelData.name)
            text: qsTr("同时 %1 个").arg(modelData.maxActive)
            function save() { app.setQueue(modelData.name, maxActive.currentIndex + 1, startCron.text, stopCron.text) }
            SegmentedControl {
                id: maxActive
                size: "sm"
                model: ["1", "2", "3", "4", "5"]
                currentIndex: Math.min(4, qrow.modelData.maxActive - 1)
                onActivated: qrow.save()
            }
            TextField { id: startCron; size: "sm"; implicitWidth: 136; placeholderText: qsTr("开始"); text: qrow.modelData.startCron
                        onEditingFinished: qrow.save() }
            TextField { id: stopCron; size: "sm"; implicitWidth: 136; placeholderText: qsTr("停止"); text: qrow.modelData.stopCron
                        onEditingFinished: qrow.save() }
        }
    }
}

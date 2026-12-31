// SpeedCard: the global speed in the sidebar footer: current down / up and the last minute as a graph.
import QtQuick
import QtQuick.Layouts
import HxUi
import "Fmt.js" as Fmt

Rectangle {
    id: card
    implicitHeight: col.implicitHeight + Theme.space3 * 2
    radius: Theme.radiusLg
    color: Theme.muted
    border.color: Theme.border

    ColumnLayout {
        id: col
        anchors.fill: parent
        anchors.margins: Theme.space3
        spacing: Theme.space2

        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.space2
            Icon { name: "arrow-down"; size: 14; color: Theme.chart2 }
            Text {
                text: Fmt.speed(app.downSpeed, HxUtil.formatBytes)
                color: Theme.foreground
                font.pixelSize: Theme.fontSmall
                font.weight: Font.DemiBold
                font.features: { "tnum": 1 }
            }
            Item { Layout.fillWidth: true }
            Icon { name: "arrow-up"; size: 14; color: Theme.chart1 }
            Text {
                text: Fmt.speed(app.upSpeed, HxUtil.formatBytes)
                color: Theme.mutedForeground
                font.pixelSize: Theme.fontSmall
                font.features: { "tnum": 1 }
            }
        }
        // TODO(W6): switch to SpeedGraph
        AreaChart {
            Layout.fillWidth: true
            chartHeight: 44
            axes: false
            legend: false
            capacity: 60
            label: v => Fmt.speed(v, HxUtil.formatBytes)
            series: [{ name: qsTr("上传"), values: app.upHistory, color: Theme.chart1 },
                     { name: qsTr("下载"), values: app.downHistory, color: Theme.chart2 }]
        }
        Text {
            Layout.fillWidth: true
            text: app.activeCount > 0 ? qsTr("%1 个任务在传输").arg(app.activeCount) : qsTr("空闲")
            color: Theme.textFaint
            font.pixelSize: Theme.fontCaption
            elide: Text.ElideRight
        }
    }
}

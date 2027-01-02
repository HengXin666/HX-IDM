// SpeedCard: the global speed in the sidebar footer: down / up now, the last minute as a sparkline, and the
// real byte totals of the tasks still downloading (done / exact size), and the time until the slowest of them is
// done (its own ETA; hidden when any of them has none or only an estimated size). It sits on the sidebar's glass,
// so it takes the glass inks and a hover-strength veil instead of an opaque card.
import QtQuick
import QtQuick.Layouts
import HxUi
import "Fmt.js" as Fmt

Rectangle {
    id: card
    implicitHeight: col.implicitHeight + Theme.space3 * 2
    radius: Theme.radiusLg
    color: Theme.glassHover

    readonly property var unfinished: ["downloading", "queued", "resolving", "verifying"]
    // sums over every task's rows: a change of any of them asks for a new sum, made at most 4 times a second (a
    // burst of added or ticking tasks is one O(n) pass, not one per change)
    property int rev: 0
    property var totals: ({ done: 0, size: 0, unknown: 0, open: 0, slowest: -1 })
    onRevChanged: if (!sumTimer.running) sumTimer.start()
    Timer { id: sumTimer; interval: 250; onTriggered: card.totals = card.sum() }
    function sum() {
        let done = 0, all_ = 0, size = 0, unknown = 0, open = 0
        const all = []
        for (let i = 0; i < rows.count; ++i) {
            const r = rows.objectAt(i) as TaskSum
            if (!r || card.unfinished.indexOf(r.state) < 0) continue
            const t = { state: r.state, done: r.done, total: r.total, eta: r.eta, engine: r.engine, totalExact: r.totalExact }
            all.push(t)
            ++open
            all_ += Math.max(0, r.done)
            // an HLS extrapolation or a lower bound is not a size to add up, nor are its bytes set against one
            if (Fmt.exactTotal(t)) { size += r.total; done += Math.max(0, r.done) } else ++unknown
        }
        return { done: size > 0 ? done : all_, size: size, unknown: unknown, open: open, slowest: Fmt.slowestEta(all) }
    }
    Component.onCompleted: totals = sum()
    readonly property string status: {
        if (app.activeCount === 0) return Fmt.idleText(app.tasks.counts)
        const parts = [qsTr("%1 个在传输").arg(app.activeCount)]
        if (totals.slowest >= 0) parts.push(qsTr("全部完成还需 %1").arg(Fmt.eta(totals.slowest)))
        return parts.join(" · ")
    }

    component TaskSum: QtObject {
        required property string state
        required property real done
        required property real total
        required property real eta
        required property string engine
        required property var totalExact
    }
    Instantiator {
        id: rows
        model: app.tasks
        delegate: TaskSum {
            onStateChanged: card.rev++
            onDoneChanged: card.rev++
            onTotalChanged: card.rev++
            onEtaChanged: card.rev++
            onTotalExactChanged: card.rev++
        }
        onObjectAdded: card.rev++
        onObjectRemoved: card.rev++
    }

    ColumnLayout {
        id: col
        anchors.fill: parent
        anchors.margins: Theme.space3
        spacing: Theme.space1

        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.space1
            Icon { name: "arrow-down"; size: 14; color: Theme.chart2 }
            Text {
                text: Fmt.speed(app.downSpeed, HxUtil.formatBytes)
                color: app.downSpeed > 0 ? Theme.glassLabel : Theme.glassLabelSecondary
                font.pixelSize: Theme.fontBody
                font.weight: Font.DemiBold
                font.features: { "tnum": 1 }
            }
            Item { Layout.fillWidth: true }
            Icon { name: "arrow-up"; size: 12; color: Theme.chart1 }
            Text {
                text: Fmt.speed(app.upSpeed, HxUtil.formatBytes)
                color: Theme.glassLabelSecondary
                font.pixelSize: Theme.fontSmall
                font.features: { "tnum": 1 }
            }
        }
        AreaChart { // the sampled speeds of the last minute, nothing interpolated
            Layout.fillWidth: true
            chartHeight: 28
            axes: false
            legend: false
            capacity: 61
            sampleSeconds: 1
            label: v => HxUtil.formatSpeed(v)
            series: [{ name: qsTr("下载"), values: app.downHistory, color: Theme.chart2 },
                     { name: qsTr("上传"), values: app.upHistory, color: Theme.chart1 }]
        }
        Text {
            Layout.fillWidth: true
            visible: card.totals.open > 0
            text: {
                const t = card.totals
                const done = HxUtil.formatBytes(t.done)
                if (t.size <= 0) return qsTr("已下载 %1").arg(done)
                const s = qsTr("%1 / %2").arg(done).arg(HxUtil.formatBytes(t.size))
                return t.unknown > 0 ? s + "\n" + qsTr("另有 %1 个大小未知").arg(t.unknown) : s
            }
            color: Theme.glassLabelSecondary
            font.pixelSize: Theme.fontCaption
            font.features: { "tnum": 1 }
            // 「另有 n 个大小未知」 does not fit beside two sizes in the sidebar: it gets its own line, never an ellipsis
            wrapMode: Text.Wrap
            maximumLineCount: 2
            elide: Text.ElideRight
        }
        Text {
            Layout.fillWidth: true
            text: card.status
            color: Theme.glassLabelFaint
            font.pixelSize: Theme.fontCaption
            elide: Text.ElideRight
        }
    }
}

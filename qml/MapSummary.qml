// MapSummary: one line under a cell map: how many cells are done, in flight and waiting.
import QtQuick
import HxUi

Text {
    property var levels: []
    property string unit: qsTr("格")
    readonly property int full: levels.filter(l => l >= 255).length
    readonly property int partial: levels.filter(l => l > 0 && l < 255).length
    text: qsTr("共 %1 %4 · 已完成 %2 · 进行中 %3").arg(levels.length).arg(full).arg(partial).arg(unit)
    color: Theme.mutedForeground
    font.pixelSize: Theme.fontCaption
    font.features: { "tnum": 1 }
}

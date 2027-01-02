// What the module logged, kept on this phone (History.h): the drift of both oscillators next to the
// temperature and the humidity, on the same time line.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ColumnLayout {
    id: p
    property int range: 86400
    property real spot: -1
    // only when the page is on the screen: reading weeks of log takes a moment
    readonly property var log: visible ? (logbook.rev, logbook.series(range, 240)) : ({})
    readonly property double at: spot < 0 || !log.to ? 0 : log.from + (log.to - log.from) * spot
    spacing: 8

    RowLayout {
        spacing: 6
        Repeater {
            model: [["Hour", 3600], ["Day", 86400], ["Week", 604800], ["All", 0]]
            Btn {
                required property var modelData
                Layout.fillWidth: true; Layout.preferredWidth: 10; implicitHeight: 40; font.pixelSize: 14
                text: modelData[0]; on: p.range === modelData[1]
                onClicked: p.range = modelData[1]
            }
        }
    }
    Chart {
        Layout.fillWidth: true; Layout.fillHeight: true; Layout.preferredHeight: 14
        title: "Drift"; unit: "ct"; from: p.log.from || 0; to: p.log.to || 1; spot: p.spot
        lines: [{ name: "VCO 1", color: win.cVco[0], data: p.log.drift1 }, { name: "VCO 2", color: win.cVco[1], data: p.log.drift2 }]
        onTouched: w => p.spot = w
    }
    Chart {
        Layout.fillWidth: true; Layout.fillHeight: true; Layout.preferredHeight: 10
        title: "Temperature"; unit: "°C"; from: p.log.from || 0; to: p.log.to || 1; spot: p.spot
        lines: [{ name: "", color: win.cText, data: p.log.temp }]
        onTouched: w => p.spot = w
    }
    Chart {
        Layout.fillWidth: true; Layout.fillHeight: true; Layout.preferredHeight: 11
        title: "Humidity"; unit: "%"; times: true; from: p.log.from || 0; to: p.log.to || 1; spot: p.spot
        lines: [{ name: "", color: win.cText, data: p.log.rh }]
        onTouched: w => p.spot = w
    }
    Txt {
        Layout.fillWidth: true; font.pixelSize: 12; dim: true; horizontalAlignment: Text.AlignHCenter
        text: p.at ? Qt.formatDateTime(new Date(p.at * 1000), "ddd d MMM, HH:mm")
            : logbook.busy ? "Copying the log from the module, " + Math.round(logbook.part * 100) + " %"
            : logbook.last ? (logbook.minutes / 1440).toFixed(1) + " days on this phone, up to " + Qt.formatDateTime(new Date(logbook.last * 1000), "d MMM HH:mm")
            : "Nothing copied yet. This needs firmware 3.56 on the module"
    }
}

// Temperature and humidity: the value now, and the last 10 minutes while the app is open.
import QtQuick
import QtQuick.Layouts

ColumnLayout {
    spacing: 14
    Repeater {
        model: [{ t: "Temperature", u: "°C", k: "temp", d: 2, least: 0.5 }, { t: "Humidity", u: "%", k: "rh", d: 1, least: 2 }]
        Card {
            id: c
            required property var modelData
            readonly property var points: modelData.k === "temp" ? synth.temps : synth.hums
            Layout.fillWidth: true; Layout.fillHeight: true; Layout.maximumHeight: 320
            ColumnLayout {
                anchors { fill: parent; margins: 16 }
                Txt { text: c.modelData.t; dim: true }
                Text {
                    text: synth.live.sht ? synth.live[c.modelData.k].toFixed(c.modelData.d) + " " + c.modelData.u : "No sensor"
                    color: win.cText; font.pixelSize: 40; font.family: "serif"
                }
                Canvas {
                    id: plot
                    Layout.fillWidth: true; Layout.fillHeight: true
                    property var pts: c.points
                    property color ink: win.cAccent
                    onPtsChanged: requestPaint()
                    onInkChanged: requestPaint()
                    onWidthChanged: requestPaint()
                    onHeightChanged: requestPaint()
                    onPaint: {
                        const g = getContext("2d"), n = pts.length
                        g.clearRect(0, 0, width, height)
                        let lo = Math.min(...pts), hi = Math.max(...pts)
                        if (n < 2) { low.text = high.text = ""; return }
                        // Never zoom in further than `least`, or the noise of the sensor looks like a storm
                        const grow = Math.max(0, c.modelData.least - (hi - lo)) / 2
                        lo -= grow; hi += grow
                        low.text = lo.toFixed(1); high.text = hi.toFixed(1)
                        const right = width - 44
                        g.strokeStyle = win.cLine; g.lineWidth = 1
                        for (const y of [8, height - 8]) { g.beginPath(); g.moveTo(0, y); g.lineTo(right, y); g.stroke() }
                        g.strokeStyle = ink; g.lineWidth = 2; g.lineJoin = "round"
                        g.beginPath()
                        for (let i = 0; i < n; i++) {
                            const x = right * (1 - (n - 1 - i) / 119), y = height - 8 - (height - 16) * (pts[i] - lo) / (hi - lo)
                            i ? g.lineTo(x, y) : g.moveTo(x, y)
                        }
                        g.stroke()
                    }
                    Txt { id: high; anchors { right: parent.right; top: parent.top }  dim: true; font.pixelSize: 12 }
                    Txt { id: low; anchors { right: parent.right; bottom: parent.bottom } dim: true; font.pixelSize: 12 }
                }
                Txt { text: c.points.length < 2 ? "The graph starts after a few seconds" : "Last 10 minutes"; dim: true; font.pixelSize: 12 }
            }
        }
    }
}

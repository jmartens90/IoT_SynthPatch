// One graph of the History page: one or two lines over time. Hold your finger on it to read a moment.
import QtQuick

Item {
    id: g
    property string title: ""
    property string unit: ""
    property int digits: 1
    property var lines: []        // [{name, color, data: {v, any, lo, hi}}], data as History.series() gives it
    property double from: 0       // unix time
    property double to: 1
    property bool times: false    // write the time under it
    property real spot: -1        // where the finger is, 0..1. All graphs of the page share it
    signal touched(real where)

    readonly property var full: lines.filter(l => l.data && l.data.any)
    readonly property int count: full.length ? full[0].data.v.length : 0
    readonly property int here: spot >= 0 && count ? Math.min(count - 1, Math.floor(spot * count)) : -1
    // a range with some air, and never so small that noise fills the graph
    readonly property real low: full.length ? Math.min(...full.map(l => l.data.lo)) : 0
    readonly property real high: full.length ? Math.max(...full.map(l => l.data.hi)) : 1
    readonly property real step: {
        const raw = Math.max(high - low, 0.8) / 3, p = Math.pow(10, Math.floor(Math.log10(raw)))
        return [1, 2, 5, 10].map(k => k * p).find(k => k >= raw)
    }
    readonly property real y0: Math.floor(low / step) * step
    readonly property real y1: Math.max(y0 + step, Math.ceil(high / step) * step)
    function num(v) { return v === null || v === undefined ? "–" : (unit === "ct" && v > 0 ? "+" : "") + v.toFixed(digits) }
    function newest(d) { for (let i = d.v.length - 1; i >= 0; i--) if (d.v[i] !== null) return d.v[i]; return null }
    function clock(t) {
        const d = new Date(t * 1000)
        return to - from > 90000 ? Qt.formatDateTime(d, "ddd d MMM") : Qt.formatDateTime(d, "HH:mm")
    }

    Rectangle { anchors.fill: parent; color: win.cPanel; border.color: win.cLine; radius: 3 }
    Txt { id: head; x: 12; y: 8; text: g.title; font.pixelSize: 13; dim: true }
    Row {   // the value of now, or under the finger
        anchors { right: parent.right; rightMargin: 12; verticalCenter: head.verticalCenter }
        spacing: 12
        Repeater {
            model: g.lines
            Row {
                required property var modelData
                visible: !!modelData.data && modelData.data.any; spacing: 5
                Rectangle { width: 12; height: 3; color: parent.modelData.color; anchors.verticalCenter: parent.verticalCenter }
                Txt { visible: g.lines.length > 1; text: parent.modelData.name; font.pixelSize: 12; dim: true; anchors.verticalCenter: parent.verticalCenter }
                Txt {
                    text: parent.visible ? g.num(g.here >= 0 ? parent.modelData.data.v[g.here] : g.newest(parent.modelData.data)) + " " + g.unit : ""
                    font.pixelSize: 15
                }
            }
        }
    }
    Txt { visible: g.full.length === 0; anchors.centerIn: parent; text: "Nothing in this time"; dim: true; font.pixelSize: 13 }
    Canvas {
        id: plot
        anchors { fill: parent; leftMargin: 42; rightMargin: 12; topMargin: 34; bottomMargin: g.times ? 26 : 12 }
        readonly property var watch: [g.lines, g.y0, g.y1, win.dark, width, height]
        onWatchChanged: requestPaint()
        onPaint: {
            const c = getContext("2d")
            c.reset()
            if (!g.full.length) return
            const y = v => height - (v - g.y0) / (g.y1 - g.y0) * height
            c.strokeStyle = win.cLine; c.lineWidth = 1
            for (let v = g.y0; v <= g.y1 + g.step / 2; v += g.step) { c.beginPath(); c.moveTo(0, y(v)); c.lineTo(width, y(v)); c.stroke() }
            c.lineWidth = 2; c.lineJoin = "round"; c.lineCap = "round"
            for (const l of g.full) {
                c.strokeStyle = l.color
                c.beginPath()
                let down = false
                const v = l.data.v
                for (let i = 0; i < v.length; i++) {
                    if (v[i] === null) { down = false; continue }   // a hole: the module was off, or you played
                    const x = (i + 0.5) / v.length * width
                    if (down) c.lineTo(x, y(v[i])); else { c.moveTo(x, y(v[i])); c.lineTo(x + 0.5, y(v[i])) }
                    down = true
                }
                c.stroke()
            }
        }
        Repeater {   // the numbers at the lines
            model: g.full.length ? Math.round((g.y1 - g.y0) / g.step) + 1 : 0
            Txt {
                required property int index
                x: -width - 6; y: plot.height - index * g.step / (g.y1 - g.y0) * plot.height - height / 2
                font.pixelSize: 11; dim: true
                text: (g.y0 + index * g.step).toFixed(g.step < 1 ? 1 : 0)
            }
        }
        Repeater {
            model: g.times && g.full.length ? 3 : 0
            Txt {
                required property int index
                y: plot.height + 7; x: (plot.width - width) * index / 2; font.pixelSize: 11; dim: true
                text: g.clock(g.from + (g.to - g.from) * index / 2)
            }
        }
        Rectangle { visible: g.here >= 0; x: (g.here + 0.5) / g.count * plot.width; width: 1; height: plot.height; color: win.cText; opacity: 0.6 }
    }
    MouseArea {
        anchors.fill: plot
        function tell(m) { g.touched(Math.max(0, Math.min(1, m.x / width))) }
        onPressed: m => tell(m)
        onPositionChanged: m => tell(m)
        onReleased: g.touched(-1)
        onCanceled: g.touched(-1)
    }
}

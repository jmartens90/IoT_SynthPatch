// A line of points 0..1. Small: just the line, in a tile. Full: with volts, the voltage of now, and the
// pieces you can tap (attack, decay...).
import QtQuick
import QtQuick.Controls

Item {
    id: g
    property var curve: null        // {y, lo, hi, parts} from synth.curve()
    property bool full: false
    property real now: NaN          // volts, NaN = not known
    signal tapped(string id)

    readonly property var parts: full && curve ? curve.parts : []
    readonly property int foot: parts.length ? 46 : 0
    function at(volts) { return plot.height * (1 - Math.max(0, Math.min(1, (volts - curve.lo) / (curve.hi - curve.lo)))) }
    function volts(v) { return Math.abs(v) < 1 && v !== 0 ? Math.round(v * 1200) + " ct" : (v > 0 ? "+" : "") + Math.round(v * 10) / 10 + " V" }

    Rectangle {
        visible: g.full; anchors.fill: parent
        color: win.cPanel; border.color: win.cLine; radius: 3
    }
    Item {
        id: plot
        anchors { fill: parent; margins: g.full ? 12 : 0; rightMargin: g.full ? 48 : 0; bottomMargin: g.full ? g.foot + 12 : 0 }
        Rectangle {   // 0 V
            visible: g.full && !!g.curve && g.curve.lo < 0
            width: parent.width; height: 1; color: win.cLine; y: visible ? g.at(0) : 0
        }
        Repeater {   // where one piece ends and the next one starts
            model: g.parts
            Rectangle {
                required property var modelData
                readonly property bool time: g.parts[0].name === "Attack"   // else the pieces are only buttons
                visible: modelData.from > 0; x: modelData.from * plot.width; width: 1
                y: time ? 0 : plot.height + 10; height: time ? plot.height + 12 : 30; color: win.cLine
            }
        }
        Canvas {
            id: line
            anchors.fill: parent
            readonly property var data: g.curve
            readonly property color ink: win.tint(g.curve ? g.curve.tint : "")
            onDataChanged: requestPaint()
            onInkChanged: requestPaint()
            onPaint: {
                const c = getContext("2d")
                c.reset()
                const y = data ? data.y : []
                if (!y.length) return
                c.strokeStyle = ink; c.lineWidth = g.full ? 2.5 : 1.5; c.lineJoin = "round"
                c.beginPath()
                for (let i = 0; i < y.length; i++) c.lineTo(1 + i * (width - 2) / (y.length - 1), 2 + (1 - y[i]) * (height - 4))
                c.stroke()
            }
        }
        Txt { visible: g.full && !!g.curve; text: visible ? g.volts(g.curve.hi) : ""; font.pixelSize: 11; dim: true; anchors { left: parent.right; leftMargin: 6; top: parent.top } }
        Txt { visible: g.full && !!g.curve; text: visible ? g.volts(g.curve.lo) : ""; font.pixelSize: 11; dim: true; anchors { left: parent.right; leftMargin: 6; bottom: parent.bottom } }
        Item {   // the voltage on the jack at this moment
            visible: g.full && !!g.curve && !isNaN(g.now)
            width: parent.width; y: visible ? g.at(g.now) : 0
            Rectangle { x: -12; width: 10; height: 4; y: -2; color: win.cText }
            Txt { x: 4; y: parent.y > plot.height / 2 ? -18 : 2; text: isNaN(g.now) ? "" : "now " + g.now.toFixed(1) + " V"; font.pixelSize: 11 }
        }
    }
    Repeater {
        model: g.parts
        AbstractButton {
            id: b
            required property var modelData
            x: 12 + modelData.from * plot.width; width: (modelData.to - modelData.from) * plot.width; height: g.height
            onClicked: g.tapped(modelData.id)
            background: Rectangle { color: win.cAccent; opacity: b.down ? 0.15 : 0 }
            contentItem: Item {
                Column {
                    anchors { left: parent.left; right: parent.right; bottom: parent.bottom; bottomMargin: 8; leftMargin: 5 }
                    Txt { width: parent.width; text: b.modelData.name; font.pixelSize: 11; dim: true }
                    Txt { width: parent.width; text: b.modelData.value; font.pixelSize: 13 }
                }
            }
        }
    }
}

// Tuner: both oscillators, the note, how far off, and whether the module keeps them in tune.
// Tools: the tuning pages of the module's own screen, to use from the phone.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: p
    property bool big: false     // the large tuner
    readonly property bool inTool: synth.tool.tool > 0
    readonly property bool deep: inTool || big
    function back() {
        if (inTool) synth.closeTool()
        else big = false
    }
    // the module holds its pitch jacks for an open tool, so leaving this page closes it
    onVisibleChanged: if (!visible) synth.closeTool()

    // --- the page itself: both pitches at a glance, the tools, and the long test when one runs
    ColumnLayout {
        anchors.fill: parent; spacing: 10
        visible: !p.big && !p.inTool
        RowLayout {
            spacing: 8
            Repeater {
                model: 2
                AbstractButton {
                    id: o
                    required property int index
                    readonly property var ch: synth.live.ch ? synth.live.ch[index] : ({})
                    readonly property bool ok: ch.signal === true && ch.hz > 0
                    readonly property real err: ok && ch.err ? ch.err : 0
                    Layout.fillWidth: true; Layout.preferredWidth: 10; implicitHeight: 118
                    onClicked: p.big = true
                    background: Rectangle {
                        radius: 3; color: win.cPanel; border.color: win.cLine; opacity: o.down ? 0.7 : 1
                        Rectangle { width: 4; height: parent.height; color: win.tint("pitch") }
                    }
                    contentItem: Item {
                        Txt { x: 10; y: 4; text: "Oscillator " + (o.index + 1); dim: true; font.pixelSize: 12 }
                        Text { x: 10; y: 22; text: o.ok ? synth.noteName(o.ch.hz) : "No signal"; color: win.cText; font { pixelSize: o.ok ? 32 : 20; family: "serif" } }
                        Txt { visible: o.ok; y: 38; anchors { right: parent.right; rightMargin: 8 } text: (o.err > 0 ? "+" : "") + o.err.toFixed(Math.abs(o.err) < 100 ? 1 : 0) + " ct" }
                        Item {
                            x: 10; width: parent.width - 18; height: 12; y: 66
                            Rectangle { width: parent.width; height: 2; y: 5; color: win.cLine }
                            Rectangle { width: 2; height: parent.height; x: parent.width / 2 - 1; color: win.cDim }
                            Rectangle { visible: o.ok; width: 5; height: parent.height; radius: 1; color: win.cAccent; x: (parent.width - width) * (Math.max(-50, Math.min(50, o.err)) + 50) / 100 }
                        }
                        Txt { x: 10; y: 86; width: parent.width - 18; dim: true; font.pixelSize: 12; text: o.ch.mode === "hold" ? "Kept in tune" : "Drifts freely" }
                    }
                }
            }
        }
        Text { text: "Calibrate and measure"; color: win.cText; font { pixelSize: 18; family: "serif"; italic: true } }
        Tiles {
            Layout.fillWidth: true; Layout.fillHeight: true
            tiles: [{ title: "Both oscillators", value: "Tuner", sub: "Large, and keep a pitch", tint: "pitch", n: 0 },
                    { title: "Octaves right", value: "VCO calibration", sub: "Before you play", tint: "pitch", n: 1 },
                    { title: "All 88 keys, once", value: "Piano sweep", sub: "A few minutes", tint: "pitch", n: 2 },
                    { title: "In the background", value: "Monitor", sub: "Warns when it drifts", tint: "gate", n: 3 },
                    { title: "Temperature and V/oct", value: "24 h, 6 notes", sub: "One note per octave", tint: "env", n: 4 },
                    { title: "Temperature and V/oct", value: "24 h, 88 keys", sub: "Every key", tint: "env", n: 5 }]
            onTapped: tile => tile.n ? synth.openTool(tile.n) : p.big = true
        }
        AbstractButton {   // the test that runs now
            id: run
            readonly property var t: synth.live.test || ({})
            function clock(s) { return Math.floor(s / 3600) + ":" + String(Math.floor(s / 60) % 60).padStart(2, "0") }
            visible: t.on === 1; Layout.fillWidth: true; implicitHeight: 76
            onClicked: synth.openTool(t.keys ? 5 : 4)
            background: Rectangle {
                radius: 3; color: win.cPanel; border.color: win.cLine; opacity: run.down ? 0.7 : 1
                Rectangle { width: 4; height: parent.height; color: win.cAccent }
            }
            contentItem: Item {
                Txt { x: 10; y: 6; text: run.t.keys ? "88-key test is running" : "6-note test is running" }
                Txt { y: 6; anchors { right: parent.right; rightMargin: 8 } text: synth.live.temp ? synth.live.temp.toFixed(1) + " °C" : "" }
                Txt {
                    x: 10; y: 27; dim: true; font.pixelSize: 13
                    text: (run.t.duration ? run.clock(run.t.elapsed || 0) + " of " + run.clock(run.t.duration) : run.clock(run.t.elapsed || 0)) + " h, "
                        + run.t.done + (run.t.planned ? " of " + run.t.planned : "") + " sweeps"
                }
                Rectangle {
                    x: 10; y: 52; width: parent.width - 18; height: 4; color: win.cRaise
                    Rectangle { height: parent.height; color: win.cAccent; width: parent.width * (run.t.duration ? Math.min(1, run.t.elapsed / run.t.duration) : 0) }
                }
            }
        }
    }

    ColumnLayout {
        anchors.fill: parent; spacing: 12
        visible: p.big && !p.inTool
        RowLayout {
            spacing: 12
            Btn { text: "Back"; implicitWidth: 76; onClicked: p.big = false }
            Text { text: "Tuner"; color: win.cText; font.pixelSize: 20; font.family: "serif"; font.italic: true; Layout.fillWidth: true }
        }
        Repeater {
            model: 2
            Card {
                id: osc
                required property int index
                readonly property var ch: synth.live.ch ? synth.live.ch[index] : ({})
                readonly property bool ok: ch.signal === true && ch.hz > 0
                readonly property real err: ok && ch.err !== null && ch.err !== undefined ? ch.err : 0
                Layout.fillWidth: true; Layout.fillHeight: true; Layout.maximumHeight: 320
                ColumnLayout {
                    anchors { fill: parent; margins: 16 }
                    spacing: 8
                    RowLayout {
                        Txt { text: "Oscillator " + (osc.index + 1); dim: true; Layout.fillWidth: true }
                        Txt { text: osc.ok ? osc.ch.hz.toFixed(2) + " Hz" : ""; dim: true }
                    }
                    RowLayout {
                        Layout.fillHeight: true
                        Text {
                            text: osc.ok ? synth.noteName(osc.ch.hz) : "No signal"
                            color: win.cText; font.pixelSize: osc.ok ? 44 : 28; font.family: "serif"; Layout.fillWidth: true
                        }
                        Txt {
                            visible: osc.ok; font.pixelSize: 20
                            text: (osc.err > 0 ? "+" : "") + osc.err.toFixed(Math.abs(osc.err) < 100 ? 2 : 0) + " ct"
                        }
                    }
                    // From -50 to +50 cents around the target
                    Item {
                        Layout.fillWidth: true; Layout.preferredHeight: 16
                        Rectangle { width: parent.width; height: 2; anchors.verticalCenter: parent.verticalCenter; color: win.cLine }
                        Rectangle { width: 2; height: parent.height; anchors.horizontalCenter: parent.horizontalCenter; color: win.cDim }
                        Rectangle {
                            visible: osc.ok; width: 6; height: parent.height; radius: 2; color: win.cAccent
                            x: (parent.width - width) * (Math.max(-50, Math.min(50, osc.err)) + 50) / 100
                        }
                    }
                    Txt { dim: true; font.pixelSize: 13; text: osc.ch.target > 0 ? "Target " + synth.noteName(osc.ch.target) + ", " + osc.ch.target.toFixed(2) + " Hz" : "" }
                    RowLayout {
                        spacing: 10
                        Btn { text: "Keep this pitch"; on: osc.ch.mode === "hold"; enabled: osc.ok; Layout.fillWidth: true; Layout.preferredWidth: 10; onClicked: synth.keepInTune(osc.index) }
                        Btn { text: "Let it drift"; on: osc.ch.mode === "free"; Layout.fillWidth: true; Layout.preferredWidth: 10; onClicked: synth.letDrift(osc.index) }
                    }
                }
            }
        }
    }

    ToolView { anchors.fill: parent; visible: p.inTool }
}

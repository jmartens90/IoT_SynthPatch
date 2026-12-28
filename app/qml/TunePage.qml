// Both oscillators: the note, how far off, and whether the module keeps them in tune.
import QtQuick
import QtQuick.Layouts

ColumnLayout {
    spacing: 14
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

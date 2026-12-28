// Start and stop, the step that plays, and a mute button per CV jack.
import QtQuick
import QtQuick.Layouts

ColumnLayout {
    id: p
    readonly property var seq: synth.live.seq || ({})
    readonly property int mutes: synth.live.mutes || 0
    spacing: 14

    Card {
        Layout.fillWidth: true; Layout.preferredHeight: 190
        ColumnLayout {
            anchors { fill: parent; margins: 16 }
            RowLayout {
                Txt { text: p.seq.running ? "Playing" : "Stopped"; dim: true; Layout.fillWidth: true }
                Txt { text: Math.round(p.seq.bpm || 0) + " BPM"; dim: true }
            }
            Text {
                text: p.seq.step >= 0 && p.seq.step !== undefined ? "Step " + (p.seq.step + 1) : "No sequence"
                color: win.cText; font.pixelSize: 40; font.family: "serif"
                Layout.fillHeight: true; verticalAlignment: Text.AlignVCenter
            }
            RowLayout {
                spacing: 10
                Btn { text: "Start"; on: p.seq.running === true; Layout.fillWidth: true; onClicked: synth.run(true) }
                Btn { text: "Stop"; on: p.seq.running === false; Layout.fillWidth: true; onClicked: synth.run(false) }
            }
        }
    }
    Txt { text: "CV jacks"; dim: true }
    GridLayout {
        Layout.fillWidth: true; Layout.fillHeight: true
        columns: 2; columnSpacing: 10; rowSpacing: 10
        Repeater {
            model: 8
            Btn {
                required property int index
                readonly property bool muted: (p.mutes >> index) & 1
                Layout.fillWidth: true; Layout.fillHeight: true; Layout.preferredWidth: 10
                Layout.maximumHeight: 90
                text: "CV " + (index + 1) + (muted ? "  muted" : "")
                on: !muted
                onClicked: synth.mute(index + 1)
            }
        }
    }
}

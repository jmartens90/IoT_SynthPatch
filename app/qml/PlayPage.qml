// Start and stop, and the settings of the whole patch: tempo, scale, MIDI and the sequence.
import QtQuick
import QtQuick.Layouts

Item {
    id: p
    readonly property var seq: synth.live.seq || ({})
    readonly property bool deep: editor.trail.length > 0
    function back() { editor.back() }

    ColumnLayout {
        anchors.fill: parent; spacing: 10
        visible: !editor.visible
        Card {
            Layout.fillWidth: true; Layout.preferredHeight: 122
            ColumnLayout {
                anchors { fill: parent; margins: 12 }
                RowLayout {
                    Text {
                        text: p.seq.step >= 0 && p.seq.step !== undefined ? "Step " + (p.seq.step + 1) : "No sequence"
                        color: win.cText; font.pixelSize: 26; font.family: "serif"; Layout.fillWidth: true
                    }
                    Txt { text: (p.seq.running ? "Playing, " : "Stopped, ") + Math.round(p.seq.bpm || 0) + " BPM"; dim: true }
                }
                RowLayout {
                    spacing: 10
                    Btn { text: "Start"; on: p.seq.running === true; Layout.fillWidth: true; onClicked: synth.run(true) }
                    Btn { text: "Stop"; on: p.seq.running === false; Layout.fillWidth: true; onClicked: synth.run(false) }
                }
            }
        }
        Tiles {
            Layout.fillWidth: true; Layout.fillHeight: true
            tiles: synth.rigReady ? (synth.rev, synth.grid("play")) : []
            onTapped: tile => editor.open(tile)
        }
    }
    Editor { id: editor; anchors.fill: parent; visible: trail.length > 0 }
}

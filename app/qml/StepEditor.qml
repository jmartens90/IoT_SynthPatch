// One step of a sequencer: its note, how hard, or a rest.
import QtQuick
import QtQuick.Layouts

ColumnLayout {
    id: e
    required property var page
    readonly property int step: page.step
    readonly property var here: page.steps[step] || ({ note: 0, name: "", vel: 0, tied: false })
    readonly property var before: step > 0 ? page.steps[step - 1] : null
    property int octave: 4
    onHereChanged: if (here.note) octave = Math.floor(here.note / 12) - 1
    function put(note, vel) { synth.setStep(page.q, page.bank, step, note, vel) }
    spacing: 10

    RowLayout {
        spacing: 12
        Btn { text: "Back"; implicitWidth: 76; onClicked: e.page.step = -1 }
        Text { text: "Step " + (e.step + 1); color: win.cText; font.pixelSize: 20; font.family: "serif"; font.italic: true; Layout.fillWidth: true }
        Btn { text: "Previous"; implicitWidth: 84; font.pixelSize: 14; enabled: e.step > 0; onClicked: e.page.step-- }
        Btn { text: "Next"; implicitWidth: 70; font.pixelSize: 14; enabled: e.step < e.page.steps.length - 1; onClicked: e.page.step++ }
    }
    Text {
        Layout.alignment: Qt.AlignHCenter
        text: e.here.tied ? e.here.name + ", held" : e.here.note ? e.here.name : "Rest"
        color: win.cText; font.pixelSize: 40; font.family: "serif"
    }
    RowLayout {
        spacing: 8
        Btn { text: "−"; implicitWidth: 64; font.pixelSize: 22; enabled: e.octave > 0; onClicked: { e.octave--; if (e.here.note) e.put(e.here.note - 12, e.here.vel) } }
        Txt { text: "Octave " + e.octave; Layout.fillWidth: true; horizontalAlignment: Text.AlignHCenter }
        Btn { text: "+"; implicitWidth: 64; font.pixelSize: 22; enabled: e.octave < 8; onClicked: { e.octave++; if (e.here.note) e.put(e.here.note + 12, e.here.vel) } }
    }
    GridLayout {
        columns: 3; columnSpacing: 8; rowSpacing: 8
        Layout.fillWidth: true; Layout.fillHeight: true; Layout.maximumHeight: 320
        Repeater {
            model: ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"]
            Btn {
                required property string modelData
                required property int index
                readonly property int note: (e.octave + 1) * 12 + index
                Layout.fillWidth: true; Layout.preferredWidth: 10; Layout.fillHeight: true; Layout.preferredHeight: 10
                text: modelData; font.pixelSize: 18; on: e.here.note === note
                onClicked: e.put(note, e.here.vel)
            }
        }
    }
    RowLayout {
        spacing: 8
        Btn { text: "Rest"; on: !e.here.note; Layout.fillWidth: true; Layout.preferredWidth: 10; onClicked: e.put(0, 0) }
        Btn {
            text: "Hold the note before"; on: e.here.tied; enabled: !!e.before && e.before.note > 0; font.pixelSize: 14
            Layout.fillWidth: true; Layout.preferredWidth: 20; onClicked: e.put(e.before.note, 15)
        }
    }
    RowLayout {
        spacing: 8
        Repeater {
            model: [["Soft", 5], ["Normal", 0], ["Hard", 14]]
            Btn {
                required property var modelData
                Layout.fillWidth: true; Layout.preferredWidth: 10; enabled: e.here.note > 0
                text: modelData[0]; on: e.here.note > 0 && !e.here.tied && e.here.vel === modelData[1]
                onClicked: e.put(e.here.note, modelData[1])
            }
        }
    }
    Item { Layout.fillHeight: true; Layout.preferredHeight: 1 }
}

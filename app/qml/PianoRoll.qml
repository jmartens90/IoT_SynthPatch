// A bank of a sequencer as a piano roll: low notes at the bottom, time to the right, 8 steps at a time.
// Tap only, no dragging: "Note" puts a note or takes it away, "Hold" makes the note before it last until
// where you tap, "Hard" makes a note louder.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ColumnLayout {
    id: r
    required property var page
    readonly property var steps: page.steps
    readonly property int cols: 8
    readonly property int pages: Math.max(1, Math.ceil(steps.length / cols))
    readonly property int first: at * cols
    property int at: 0
    property string pen: "note"
    property int low: 48                       // the lowest key on the screen
    readonly property int keys: Math.max(12, Math.min(24, Math.floor(area.height / 27)))
    readonly property var here: steps.slice(first, first + cols)
    readonly property bool above: here.some(s => s.note >= low + keys)
    readonly property bool below: here.some(s => s.note > 0 && s.note < low)
    onPagesChanged: at = Math.min(at, pages - 1)
    spacing: 10

    function black(note) { return [1, 3, 6, 8, 10].indexOf(note % 12) >= 0 }
    function shift(by) { low = Math.max(0, Math.min(120, low + by)) }
    function fit() {   // start where the notes are
        const n = steps.filter(s => s.note > 0).map(s => s.note)
        low = n.length ? Math.floor(Math.min(...n) / 12) * 12 : 48
        at = 0
    }
    function tap(step, note) {
        if (step >= steps.length) return
        const s = steps[step]
        if (pen === "note") return synth.setStep(page.q, page.bank, step, s.note === note ? 0 : note, 0)
        if (pen === "hard") {
            if (s.note === note && !s.tied) synth.setStep(page.q, page.bank, step, note, s.vel === 14 ? 0 : 14)
            return
        }
        let from = step   // the note before this step; everything in between becomes that note, held
        while (from >= 0 && (steps[from].note !== note || steps[from].tied)) from--
        if (from < 0) return
        if (from === step) {   // on the note itself: it is short again
            for (let i = step + 1; i < steps.length && steps[i].tied; i++) synth.setStep(page.q, page.bank, i, 0, 0)
            return
        }
        const old = steps.slice()
        for (let i = from + 1; i <= step; i++) synth.setStep(page.q, page.bank, i, note, 15)
        for (let i = step + 1; i < old.length && old[i].tied; i++) synth.setStep(page.q, page.bank, i, 0, 0)
    }

    RowLayout {
        spacing: 8
        Btn { text: "Back"; implicitWidth: 70; onClicked: r.page.roll = false }
        Text {
            text: "Sequencer " + (r.page.q + 1) + ", bank " + (r.page.bank + 1); elide: Text.ElideRight
            color: win.cText; font.pixelSize: 20; font.family: "serif"; font.italic: true; Layout.fillWidth: true
        }
        Btn { text: r.page.seq.running ? "Stop" : "Start"; implicitWidth: 70; on: r.page.seq.running === true; onClicked: synth.run(!r.page.seq.running) }
    }
    RowLayout {
        spacing: 6
        Repeater {
            model: [["note", "Note"], ["hold", "Hold"], ["hard", "Hard"]]
            Btn {
                required property var modelData
                Layout.fillWidth: true; Layout.preferredWidth: 10; implicitHeight: 42; font.pixelSize: 14
                text: modelData[1]; on: r.pen === modelData[0]; onClicked: r.pen = modelData[0]
            }
        }
        // a red dot: there are notes outside the screen on that side
        Repeater {
            model: [[-12, "Lower"], [12, "Higher"]]
            Btn {
                id: oct
                required property var modelData
                Layout.fillWidth: true; Layout.preferredWidth: 10; implicitHeight: 42; font.pixelSize: 14
                text: modelData[1]; onClicked: r.shift(modelData[0])
                Rectangle { visible: oct.modelData[0] < 0 ? r.below : r.above; width: 7; height: 7; radius: 4; color: win.cAccent; anchors { right: parent.right; top: parent.top; margins: 5 } }
            }
        }
    }
    Item {
        id: area
        Layout.fillWidth: true; Layout.fillHeight: true
        readonly property real rowH: height / r.keys
        readonly property real colW: (width - 40) / r.cols
        Rectangle { anchors.fill: parent; color: win.cPanel; border.color: win.cLine; radius: 3 }
        Repeater {   // the keys, and a darker line for the black ones
            model: r.keys
            Item {
                id: key
                required property int index
                readonly property int note: r.low + r.keys - 1 - index
                y: index * area.rowH; width: area.width; height: area.rowH
                Rectangle { x: 40; width: parent.width - 40; height: parent.height; color: win.cBand; visible: r.black(key.note) }
                Rectangle { width: 40; height: parent.height; color: r.black(key.note) ? (win.dark ? "#000000" : win.cText) : win.dark ? win.cDim : win.cPanel; border.color: win.cLine }
                Txt {
                    x: 6; anchors.verticalCenter: parent.verticalCenter; font.pixelSize: 12; font.bold: key.note % 12 === 0
                    text: synth.midiName(key.note); color: (r.black(key.note) !== win.dark) ? win.cBg : win.cText
                }
                Rectangle { width: parent.width; height: 1; color: key.note % 12 === 11 ? win.cDim : win.cLine }
            }
        }
        Repeater {   // the steps
            model: r.cols
            Item {
                id: col
                required property int index
                readonly property int nr: r.first + index
                readonly property var s: r.steps[nr] || null
                readonly property var next: r.steps[nr + 1] || null
                x: 40 + index * area.colW; width: area.colW; height: area.height
                Rectangle { width: 1; height: parent.height; color: col.nr % 4 === 0 ? win.cDim : win.cLine }
                Rectangle { anchors.fill: parent; visible: !col.s; color: win.cBg; opacity: 0.85 }
                Rectangle { anchors.fill: parent; visible: r.page.now === col.nr; color: win.cAccent; opacity: 0.16 }
                Rectangle {
                    readonly property int row: col.s && col.s.note ? r.low + r.keys - 1 - col.s.note : -1
                    readonly property bool tied: !!col.s && col.s.tied
                    readonly property bool on: r.page.now === col.nr
                    visible: row >= 0 && row < r.keys
                    x: tied ? 0 : 3; y: row * area.rowH + 3; height: area.rowH - 6; radius: tied ? 0 : 3
                    width: parent.width - x - (col.next && col.next.tied ? 0 : 3)
                    color: on ? win.cAccent : win.tint("pitch")
                    Rectangle { visible: !!col.s && col.s.vel === 14; anchors.centerIn: parent; width: 6; height: 6; radius: 3; color: win.cBg }
                }
            }
        }
        MouseArea {
            anchors { fill: parent; leftMargin: 40 }
            onClicked: m => r.tap(r.first + Math.min(r.cols - 1, Math.floor(m.x / area.colW)), r.low + r.keys - 1 - Math.min(r.keys - 1, Math.floor(m.y / area.rowH)))
        }
    }
    RowLayout {
        spacing: 10
        Btn { text: "Previous"; enabled: r.at > 0; Layout.fillWidth: true; onClicked: r.at-- }
        Txt { text: "Step " + (r.first + 1) + "-" + Math.min(r.steps.length, r.first + r.cols) + " of " + r.steps.length; dim: true; font.pixelSize: 13 }
        Btn { text: "Next"; enabled: r.at < r.pages - 1; Layout.fillWidth: true; onClicked: r.at++ }
    }
}

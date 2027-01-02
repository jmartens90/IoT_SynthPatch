// The two step sequencers: tap a step to change its note, tap a bank to see or play it. And the drums (DrumGrid.qml).
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: p
    property int q: 0            // sequencer 1 or 2
    property int bank: 0         // the bank on the screen
    property bool drums: false   // the drum sequencer instead of sequencer 1 or 2
    property int step: -1        // the step you change
    property bool more: false
    property bool roll: false    // the bank as a piano roll
    property int at: 0           // steps 1-16, 17-32 ...
    readonly property var seq: synth.live.seq || ({})
    readonly property int playing: ((q ? seq.bank2 : seq.bank) || 1) - 1
    readonly property int now: seq.running && playing === bank ? synth.walk[q] : -1
    readonly property var steps: synth.rigReady ? (synth.rev, synth.steps(q, bank)) : []
    readonly property int pages: Math.max(1, Math.ceil(steps.length / 16))
    onPagesChanged: at = Math.min(at, pages - 1)
    readonly property bool deep: editor.trail.length > 0 || step >= 0 || more || roll
    function openDrum(n) { editor.open({ kind: "open", id: "d" + (n + 1) }) }
    function openNumber(id) { editor.open({ kind: "number", id: id }) }
    function back() {
        if (editor.trail.length) editor.back()
        else if (step >= 0) step = -1
        else if (roll) roll = false
        else more = false
    }

    ColumnLayout {
        anchors.fill: parent; spacing: 10
        visible: !editor.visible && p.step < 0 && !p.more && !p.roll
        RowLayout {
            spacing: 8
            Btn { text: p.seq.running ? "Stop" : "Start"; on: p.seq.running === true; Layout.fillWidth: true; Layout.preferredWidth: 10; onClicked: synth.run(!p.seq.running) }
            Btn { text: Math.round(p.seq.bpm || 0) + " BPM"; Layout.fillWidth: true; Layout.preferredWidth: 10; onClicked: editor.open({ kind: "number", id: "clock.bpm" }) }
            Btn { text: "Settings"; visible: !p.drums; Layout.fillWidth: true; Layout.preferredWidth: 10; onClicked: p.more = true }
        }
        RowLayout {
            spacing: 8
            Repeater {
                model: 3
                Btn {
                    required property int index
                    Layout.fillWidth: true; Layout.preferredWidth: 10; implicitHeight: 42
                    text: index < 2 ? "Sequencer " + (index + 1) : "Drums"; font.pixelSize: 14
                    on: index < 2 ? !p.drums && p.q === index : p.drums
                    onClicked: { p.drums = index === 2; if (index < 2) { p.q = index; p.bank = p.playing } }
                }
            }
        }
        DrumGrid { page: p; visible: p.drums; Layout.fillWidth: true; Layout.fillHeight: true }
        ColumnLayout {
        visible: !p.drums; spacing: 10
        // the banks: filled = on the screen, a line under it = playing, grey = empty
        RowLayout {
            spacing: 6
            Repeater {
                model: 8
                AbstractButton {
                    id: b
                    required property int index
                    readonly property bool here: p.bank === index
                    readonly property bool empty: synth.rigReady ? (synth.rev, synth.bankEmpty(p.q, index)) : true
                    Layout.fillWidth: true; Layout.preferredWidth: 10; implicitHeight: 44
                    onClicked: p.bank = index
                    background: Rectangle {
                        radius: 3; border.color: b.here ? win.cOn : win.cLine
                        color: b.here ? win.cOn : b.empty ? win.cPanel : win.cRaise
                        Rectangle { visible: p.playing === b.index; height: 4; radius: 2; color: win.cAccent; anchors { left: parent.left; right: parent.right; bottom: parent.bottom; margins: 5 } }
                    }
                    contentItem: Text {
                        text: b.index + 1; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter; font.pixelSize: 16
                        color: b.here ? win.cOnText : b.empty ? win.cDim : win.cText
                    }
                }
            }
        }
        RowLayout {
            visible: synth.rigReady && !(synth.rev, synth.heard(p.q)); spacing: 8
            Txt { text: "Nothing in this patch plays it yet"; dim: true; font.pixelSize: 13; Layout.fillWidth: true; wrapMode: Text.Wrap }
            Btn { text: p.q ? "Play on V/oct B" : "Play on V/oct A"; implicitHeight: 42; implicitWidth: 140; font.pixelSize: 14; onClicked: synth.choose(p.q ? "vb.plays" : "va.plays", 4 + p.q + 1) }
        }
        Item {
            id: area
            Layout.fillWidth: true; Layout.fillHeight: true
            readonly property real w: (width - 24) / 4
            readonly property real h: Math.min(92, (height - 24) / 4)
            Repeater {
                model: p.steps.slice(p.at * 16, p.at * 16 + 16)
                AbstractButton {
                    id: s
                    required property var modelData
                    required property int index
                    readonly property int nr: p.at * 16 + index
                    readonly property bool lit: p.now === nr
                    x: index % 4 * (area.w + 8); y: Math.floor(index / 4) * (area.h + 8); width: area.w; height: area.h
                    onClicked: p.step = nr
                    background: Rectangle {
                        radius: 3; border.width: s.lit ? 3 : 1; border.color: s.lit ? win.cAccent : win.cLine
                        color: s.modelData.note ? win.cRaise : win.cPanel; opacity: s.down ? 0.7 : 1
                        // how hard
                        Rectangle { visible: s.modelData.note > 0 && !s.modelData.tied; x: 8; height: 3; radius: 1; color: win.cAccent; anchors { bottom: parent.bottom; bottomMargin: 6 } width: (parent.width - 16) * (s.modelData.vel || 11) / 14 }
                    }
                    contentItem: Item {
                        Txt { x: 8; y: 5; text: s.nr + 1; font.pixelSize: 11; dim: true }
                        Text {
                            anchors.centerIn: parent; font.pixelSize: 19
                            text: s.modelData.tied ? "hold" : s.modelData.name; color: s.modelData.tied ? win.cDim : win.cText
                        }
                    }
                }
            }
        }
        RowLayout {
            visible: p.pages > 1; spacing: 10
            Btn { text: "Previous"; enabled: p.at > 0; Layout.fillWidth: true; onClicked: p.at-- }
            Txt { text: "Step " + (p.at * 16 + 1) + "-" + Math.min(p.steps.length, p.at * 16 + 16); dim: true }
            Btn { text: "Next"; enabled: p.at < p.pages - 1; Layout.fillWidth: true; onClicked: p.at++ }
        }
        RowLayout {
            spacing: 8
            Btn { text: p.playing === p.bank ? "Plays" : "Play this"; on: p.playing === p.bank; Layout.fillWidth: true; Layout.preferredWidth: 10; font.pixelSize: 14; onClicked: synth.playBank(p.q, p.bank) }
            Btn { text: "Piano roll"; Layout.fillWidth: true; Layout.preferredWidth: 11; font.pixelSize: 14; onClicked: { p.roll = true; piano.fit() } }
            Btn { text: p.steps.length + " steps"; Layout.fillWidth: true; Layout.preferredWidth: 10; font.pixelSize: 14; onClicked: editor.open({ kind: "number", id: synth.stepsKey(p.q, p.bank) }) }
        }
        RowLayout {
            spacing: 8
            Btn { text: "Copy"; Layout.fillWidth: true; Layout.preferredWidth: 10; font.pixelSize: 14; onClicked: synth.copyBank(p.q, p.bank) }
            Btn { text: "Paste"; Layout.fillWidth: true; Layout.preferredWidth: 10; font.pixelSize: 14; onClicked: synth.pasteBank(p.q, p.bank) }
            Btn {   // two taps: the notes are gone after it
                id: clear
                property bool sure: false
                text: sure ? "Sure?" : "Clear"; on: sure; Layout.fillWidth: true; Layout.preferredWidth: 10; font.pixelSize: 14
                onClicked: { if (sure) synth.clearBank(p.q, p.bank); sure = !sure }
                Timer { running: clear.sure; interval: 3000; onTriggered: clear.sure = false }
            }
        }
        }
    }

    // step length, direction, transpose... and the rules that switch banks
    ColumnLayout {
        anchors.fill: parent; spacing: 10
        visible: p.more && !editor.visible
        RowLayout {
            spacing: 12
            Btn { text: "Back"; implicitWidth: 76; onClicked: p.more = false }
            Text { text: "Sequencer " + (p.q + 1); color: win.cText; font.pixelSize: 20; font.family: "serif"; font.italic: true; Layout.fillWidth: true }
        }
        Tiles {
            Layout.fillWidth: true; Layout.fillHeight: true
            tiles: synth.rigReady && p.more ? (synth.rev, synth.grid("seq" + (p.q + 1))) : []
            onTapped: tile => editor.open(tile)
        }
    }
    PianoRoll { id: piano; anchors.fill: parent; visible: p.roll && !editor.visible && !p.more; page: p }
    Editor { id: editor; anchors.fill: parent; visible: trail.length > 0 }
    StepEditor { anchors.fill: parent; visible: p.step >= 0 && !editor.visible; page: p }
}

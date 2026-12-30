// The drum sequencer: 8 drums under each other, 8 steps next to each other. Tap a step to put a hit there.
// Every drum is a gate: tap its name to choose the CV jack it goes to.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ColumnLayout {
    id: d
    property var page                // the SequencerPage around it
    property int pattern: 0
    property int at: 0               // the first step on the screen
    readonly property var hits: synth.rigReady && visible ? (synth.rev, synth.drumGrid(pattern)) : []
    readonly property var jacks: synth.rigReady && visible ? (synth.rev, synth.drumJacks()) : []
    readonly property int steps: hits.length ? hits[0].length : 16
    onStepsChanged: if (at >= steps) at = 0
    spacing: 10

    // the patterns: filled = on the screen, a line under it = the one the module plays, grey = empty
    RowLayout {
        spacing: 6
        Repeater {
            model: 8
            AbstractButton {
                id: b
                required property int index
                readonly property bool here: d.pattern === index
                readonly property bool empty: synth.rigReady ? (synth.rev, synth.drumEmpty(index)) : true
                Layout.fillWidth: true; Layout.preferredWidth: 10; implicitHeight: 44
                onClicked: d.pattern = index
                background: Rectangle {
                    radius: 3; border.color: b.here ? win.cOn : win.cLine
                    color: b.here ? win.cOn : b.empty ? win.cPanel : win.cRaise
                    Rectangle { visible: synth.live.drum_pat === b.index + 1; height: 4; radius: 2; color: win.cAccent; anchors { left: parent.left; right: parent.right; bottom: parent.bottom; margins: 5 } }
                }
                contentItem: Text {
                    text: b.index + 1; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter; font.pixelSize: 16
                    color: b.here ? win.cOnText : b.empty ? win.cDim : win.cText
                }
            }
        }
    }
    Item {
        id: area
        Layout.fillWidth: true; Layout.fillHeight: true
        readonly property real nameW: 72
        readonly property real w: (width - nameW - 8 * 5) / 8
        readonly property real h: Math.min(60, (height - 7 * 6) / 8)
        Repeater {
            model: 8
            Item {
                id: row
                required property int index
                y: index * (area.h + 6); width: area.width; height: area.h
                AbstractButton {
                    width: area.nameW; height: parent.height
                    onClicked: d.page.openDrum(row.index)
                    background: Rectangle { radius: 3; color: win.cRaise; border.color: win.cLine }
                    padding: 0
                    contentItem: Item {
                        // a low screen has room for one line
                        Column {
                            x: 8; anchors.verticalCenter: parent.verticalCenter
                            Txt { text: area.h < 36 ? (row.index + 1) + "  " + (d.jacks[row.index] ? "CV " + d.jacks[row.index] : "-") : "Drum " + (row.index + 1); font.pixelSize: 13 }
                            Txt { visible: area.h >= 36; text: d.jacks[row.index] ? "CV " + d.jacks[row.index] : "No jack"; dim: true; font.pixelSize: 11 }
                        }
                    }
                }
                Repeater {
                    model: Math.min(8, d.steps - d.at)
                    AbstractButton {
                        id: cell
                        required property int index
                        readonly property int nr: d.at + index
                        readonly property bool hit: d.hits.length > 0 && d.hits[row.index][nr] === true
                        x: area.nameW + 5 + index * (area.w + 5); width: area.w; height: parent.height
                        onClicked: synth.flipHit(d.pattern, row.index, nr)
                        background: Rectangle {
                            radius: 3; border.color: win.cLine; opacity: cell.down ? 0.7 : 1
                            color: cell.hit ? win.cAccent : cell.nr % 8 < 4 ? win.cRaise : win.cPanel
                        }
                    }
                }
            }
        }
    }
    RowLayout {
        visible: d.steps > 8; spacing: 10
        Btn { text: "Previous"; enabled: d.at > 0; Layout.fillWidth: true; onClicked: d.at -= 8 }
        Txt { text: "Step " + (d.at + 1) + "-" + Math.min(d.steps, d.at + 8); dim: true }
        Btn { text: "Next"; enabled: d.at + 8 < d.steps; Layout.fillWidth: true; onClicked: d.at += 8 }
    }
    RowLayout {
        spacing: 8
        Btn { text: "Drums to CV 1-8"; Layout.fillWidth: true; Layout.preferredWidth: 16; font.pixelSize: 14; onClicked: synth.drumsOut() }
        Btn { text: d.steps + " steps"; Layout.fillWidth: true; Layout.preferredWidth: 10; font.pixelSize: 14; onClicked: d.page.openNumber(synth.drumStepsKey(d.pattern)) }
        Btn {   // two taps: the hits are gone after it
            id: clear
            property bool sure: false
            text: sure ? "Sure?" : "Clear"; on: sure; Layout.fillWidth: true; Layout.preferredWidth: 9; font.pixelSize: 14
            onClicked: { if (sure) synth.clearDrums(d.pattern); sure = !sure }
            Timer { running: clear.sure; interval: 3000; onTriggered: clear.sure = false }
        }
    }
}

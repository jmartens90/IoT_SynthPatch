// Saved patches first, then the built-in ones. As many rows as fit; the arrows turn the page.
import QtQuick
import QtQuick.Layouts

ColumnLayout {
    id: p
    readonly property int rows: Math.max(1, Math.floor((area.height + 8) / 62))
    readonly property int pages: Math.max(1, Math.ceil(synth.patches.length / rows))
    property int at: 0
    readonly property var tints: ({ Bass: "env", Lead: "pitch", Pad: "mod", Keys: "lfo", Rhythmic: "clk", Drone: "fix", Experimental: "fix", Drums: "clk", Generative: "gate" })
    onPagesChanged: at = Math.min(at, pages - 1)
    spacing: 12

    Item {
        id: area
        Layout.fillWidth: true; Layout.fillHeight: true
        Column {
            width: parent.width; spacing: 8
            Repeater {
                model: synth.patches.slice(p.at * p.rows, (p.at + 1) * p.rows)
                Btn {
                    id: row
                    required property var modelData
                    width: parent.width; height: 54
                    on: modelData.on
                    onClicked: synth.loadPatch(modelData)
                    background: Rectangle {
                        radius: 3; color: row.on ? win.cOn : win.cPanel; border.color: row.on ? win.cOn : win.cLine; opacity: row.down ? 0.7 : 1
                        Rectangle { width: 4; height: parent.height; color: row.modelData.preset < 0 ? win.cAccent : win.tint(p.tints[row.modelData.cat]) }
                    }
                    contentItem: RowLayout {
                        Txt { text: row.modelData.name; Layout.fillWidth: true; leftPadding: 8; font.pixelSize: 16; color: row.on ? win.cOnText : win.cText }
                        Txt { text: row.modelData.cat; rightPadding: 8; font.pixelSize: 13; color: row.on ? win.cOnText : win.cDim }
                    }
                }
            }
        }
        Txt { anchors.centerIn: parent; visible: synth.patches.length === 0; text: "Fetching the list"; dim: true }
    }
    RowLayout {
        visible: p.pages > 1; spacing: 10
        Btn { text: "Previous"; enabled: p.at > 0; Layout.fillWidth: true; onClicked: p.at-- }
        Txt { text: (p.at + 1) + " of " + p.pages; dim: true }
        Btn { text: "Next"; enabled: p.at < p.pages - 1; Layout.fillWidth: true; onClicked: p.at++ }
    }
}

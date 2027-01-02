// The patch bay: the patches you want at hand, in your order. And the rules that go to another one by themselves.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: p
    property string section: "bay"
    property bool edit: false
    property int place: -1          // choosing a patch for this place
    property string group: "Saved"
    readonly property bool deep: editor.trail.length > 0 || place >= 0 || edit
    function back() {
        if (editor.trail.length) editor.back()
        else if (place >= 0) place = -1
        else edit = false
    }

    ColumnLayout {
        anchors.fill: parent; spacing: 10
        visible: !editor.visible && p.place < 0
        RowLayout {
            spacing: 6
            Repeater {
                model: [["bay", "Patch bay"], ["rules", "Switch by itself"]]
                Btn {
                    required property var modelData
                    Layout.fillWidth: true; Layout.preferredWidth: 10; implicitHeight: 42; font.pixelSize: 14
                    text: modelData[1]; on: p.section === modelData[0]
                    onClicked: { p.section = modelData[0]; p.edit = false }
                }
            }
        }
        Txt {
            Layout.fillWidth: true; wrapMode: Text.Wrap; dim: true; font.pixelSize: 13
            text: p.section === "rules" ? "Go to another patch from a gate, a button, a key or a voltage."
                : p.edit ? "Tap a place to put another patch there."
                : synth.bay.length ? "" : "Nothing here yet. Tap Edit to add the patches you use most."
            visible: text !== ""
        }
        Tiles {
            visible: p.section === "bay"; choosing: true
            Layout.fillWidth: true; Layout.fillHeight: true
            tiles: {
                const t = synth.bay.map((b, i) => ({ title: b.name, sub: "Place " + (i + 1), on: !p.edit && b.name === synth.active, at: i }))
                if (p.edit && t.length < 32) t.push({ title: "Add a patch", sub: "Place " + (t.length + 1), on: false, at: t.length })
                return t
            }
            onTapped: tile => {
                if (!p.edit) return synth.bayLoad(tile.at)
                p.group = "Saved"
                p.place = tile.at
            }
        }
        RowLayout {
            visible: p.section === "bay"; spacing: 10
            Btn { text: "Back one"; visible: !p.edit; enabled: synth.bay.length > 0; Layout.fillWidth: true; Layout.preferredWidth: 10; onClicked: synth.bayStep(-1) }
            Btn { text: "Next one"; visible: !p.edit; enabled: synth.bay.length > 0; Layout.fillWidth: true; Layout.preferredWidth: 10; onClicked: synth.bayStep(1) }
            Btn { text: p.edit ? "Done" : "Edit"; on: p.edit; Layout.fillWidth: true; Layout.preferredWidth: 10; onClicked: p.edit = !p.edit }
        }
        Tiles {
            visible: p.section === "rules"
            Layout.fillWidth: true; Layout.fillHeight: true
            tiles: (synth.rev, synth.grid("patchrules"))
            onTapped: tile => editor.open(tile)
        }
    }
    Editor { id: editor; anchors.fill: parent; visible: trail.length > 0 }

    // which patch goes to this place
    ColumnLayout {
        id: choose
        anchors.fill: parent; spacing: 10
        visible: p.place >= 0
        readonly property var groups: {
            const g = []
            for (const x of synth.patches) if (g.indexOf(x.cat) < 0) g.push(x.cat)
            return g
        }
        RowLayout {
            spacing: 12
            Btn { text: "Back"; implicitWidth: 76; onClicked: p.place = -1 }
            Text { text: "Place " + (p.place + 1); color: win.cText; font.pixelSize: 20; font.family: "serif"; font.italic: true; Layout.fillWidth: true }
            Btn { text: "Take out"; implicitWidth: 100; visible: p.place < synth.bay.length; onClicked: { synth.bayRemove(p.place); p.place = -1 } }
        }
        GridLayout {
            columns: 3; columnSpacing: 8; rowSpacing: 8
            Repeater {
                model: choose.groups
                Btn {
                    required property string modelData
                    Layout.fillWidth: true; Layout.preferredWidth: 10; implicitHeight: 42; font.pixelSize: 14
                    text: modelData; on: p.group === modelData; onClicked: p.group = modelData
                }
            }
        }
        Tiles {
            choosing: true; Layout.fillWidth: true; Layout.fillHeight: true
            tiles: synth.patches.filter(x => x.cat === p.group).map(x => {
                const at = synth.bay.findIndex(b => b.name === x.name && b.preset === (x.preset >= 0))
                return { title: x.name, sub: at < 0 ? "" : "Now on place " + (at + 1), on: at === p.place, patch: x }
            })
            onTapped: tile => { synth.bayPut(p.place, tile.patch); p.place = -1 }
        }
    }
}

// Build a patch: tap a jack, a gate or a button, and choose what it does. Then save it in the module.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: p
    property string section: "jacks"
    property string ask: ""   // "" | "save" | "new": what the top of the page asks
    readonly property bool deep: editor.trail.length > 0 || ask !== ""
    function back() {
        if (ask) ask = ""
        else editor.back()
    }
    Connections {   // another patch: the way you came may not exist in it
        target: synth
        function onPatchesChanged() { if (p.was !== synth.active) { p.was = synth.active; editor.trail = [] } }
    }
    property string was: ""

    ColumnLayout {
        anchors.fill: parent; spacing: 10
        visible: !editor.visible && !p.ask
        RowLayout {
            spacing: 8
            Text {
                Layout.fillWidth: true; elide: Text.ElideRight
                text: (synth.active || "New patch") + (synth.modified ? " *" : "")
                color: win.cText; font.pixelSize: 20; font.family: "serif"; font.italic: true
            }
            Btn { text: "New"; implicitWidth: 70; onClicked: synth.modified ? p.ask = "new" : synth.newPatch() }
            Btn { text: "Save"; implicitWidth: 70; on: synth.modified; onClicked: { name.text = synth.active; p.ask = "save" } }
        }
        RowLayout {
            spacing: 6
            Repeater {
                model: [["jacks", "Jacks"], ["gates", "Gates"], ["buttons", "Buttons"], ["settings", "Settings"]]
                Btn {
                    required property var modelData
                    Layout.fillWidth: true; Layout.preferredWidth: 10; implicitHeight: 42; font.pixelSize: 14
                    text: modelData[1]; on: p.section === modelData[0]
                    onClicked: p.section = modelData[0]
                }
            }
        }
        Tiles {
            Layout.fillWidth: true; Layout.fillHeight: true
            tiles: synth.rigReady ? (synth.rev, synth.grid(p.section)) : []
            onTapped: tile => editor.open(tile)
        }
        Txt { visible: !synth.rigReady; text: "Reading the patch"; dim: true; Layout.alignment: Qt.AlignHCenter }
    }

    Editor { id: editor; anchors.fill: parent; visible: trail.length > 0 && !p.ask }

    // At the top, so the keyboard doesn't cover it
    ColumnLayout {
        visible: p.ask !== ""
        anchors { left: parent.left; right: parent.right; top: parent.top }
        spacing: 14
        Text {
            text: p.ask === "new" ? "Start a new patch?" : "Save in the module"
            color: win.cText; font.pixelSize: 22; font.family: "serif"
        }
        Txt {
            Layout.fillWidth: true; wrapMode: Text.Wrap; dim: true
            text: p.ask === "new" ? "The changes you made to this patch are not saved."
                : synth.isSaved(name.text) ? "There is a patch with this name. Saving replaces it." : "Letters, digits, spaces, - and _"
        }
        TextField {
            id: name
            visible: p.ask === "save"
            Layout.fillWidth: true; implicitHeight: 52
            maximumLength: 24; font.pixelSize: 18; color: win.cText
            validator: RegularExpressionValidator { regularExpression: /[A-Za-z0-9 _-]*/ }
            background: Rectangle { color: win.cPanel; border.color: win.cLine; radius: 3 }
        }
        RowLayout {
            spacing: 10
            Btn { text: "Cancel"; Layout.fillWidth: true; Layout.preferredWidth: 10; onClicked: { name.focus = false; p.ask = "" } }
            Btn {
                on: true; Layout.fillWidth: true; Layout.preferredWidth: 10
                enabled: p.ask === "new" || name.text.trim() !== ""
                text: p.ask === "new" ? "New patch" : synth.isSaved(name.text) ? "Replace" : "Save"
                onClicked: {
                    if (p.ask === "new") synth.newPatch()
                    else synth.savePatch(name.text)
                    name.focus = false
                    p.ask = ""
                }
            }
        }
    }
}

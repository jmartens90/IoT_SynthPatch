// Build a patch: drag modules onto the board (Board.qml), connect them, and save it in the module.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: p
    property bool advanced: false
    property string section: ""   // "" = the board, or a list of tiles: "jacks" "gates" "buttons" "settings"
    property bool starting: false // the templates are open
    property string ask: ""   // "" | "save" | "new": what the top of the page asks
    readonly property bool deep: editor.trail.length > 0 || ask !== "" || section !== "" || starting || sheet.shown || board.armed !== ""
    function back() {
        if (ask) ask = ""
        else if (editor.trail.length) editor.back()
        else if (section) section = ""
        else if (starting) starting = false
        else if (sheet.shown) sheet.close()
        else board.armed = ""
    }
    function press(button) {
        board.armed = ""
        if (button === "Undo") synth.undo()
        if (button === "Clear") synth.startTemplate("Empty")
        if (button === "Templates") starting = true
        if (button === "Save") { name.text = synth.active; ask = "save" }
        if (button === "Advanced") advanced = !advanced
    }
    Connections {   // another patch: the way you came may not exist in it
        target: synth
        function onPatchesChanged() { if (p.was !== synth.active) { p.was = synth.active; editor.trail = []; sheet.close(); board.armed = "" } }
    }
    property string was: ""

    // ---- the board, with its buttons above it and the modules to choose from below it
    ColumnLayout {
        anchors.fill: parent; spacing: 8
        visible: !editor.visible && !p.ask && !p.section && !p.starting
        RowLayout {
            spacing: 6
            Repeater {
                model: ["Undo", "Clear", "Templates", "Save", "Advanced"]
                Btn {
                    required property string modelData
                    Layout.fillWidth: true; Layout.preferredWidth: 10; implicitHeight: 38; font.pixelSize: 12; padding: 2
                    text: modelData
                    on: modelData === "Advanced" ? p.advanced : modelData === "Save" && synth.modified
                    enabled: synth.rigReady && (modelData !== "Undo" || synth.canUndo) && (modelData !== "Clear" || board.nodes.length + board.cables.length > 0)
                    onClicked: p.press(modelData)
                }
            }
        }
        RowLayout {   // what the board leaves out: every jack, gate and button as a list
            visible: p.advanced; spacing: 6
            Repeater {
                model: [["jacks", "All jacks"], ["gates", "Gates"], ["buttons", "Buttons"], ["settings", "Settings"]]
                Btn {
                    required property var modelData
                    Layout.fillWidth: true; Layout.preferredWidth: 10; implicitHeight: 34; font.pixelSize: 12; padding: 2
                    text: modelData[1]
                    onClicked: p.section = modelData[0]
                }
            }
        }
        Txt {   // how heavy the patch is (firmware 3.60): the real limit, not a number of modules
            readonly property real load: synth.live.engine && synth.live.engine.load !== undefined ? synth.live.engine.load : -1
            visible: load >= 85 || (p.advanced && load >= 0)
            Layout.fillWidth: true; wrapMode: Text.Wrap; font.pixelSize: 12; dim: load < 85
            text: load < 85 ? "Load " + load + " %" : "Load " + load + " %: this patch is getting too heavy. Take out a module, or samples"
        }
        Board {
            id: board
            Layout.fillWidth: true; Layout.fillHeight: true
            advanced: p.advanced
            onTappedNode: id => sheet.show(id)
            onTappedCable: c => sheet.showCable(c)
        }
        Grid {
            id: list
            readonly property var all: synth.rigReady ? synth.kinds(p.advanced) : []
            readonly property int fit: columns * (p.height > 560 ? 2 : 1)
            readonly property int per: all.length > fit ? fit - 1 : fit   // the last place is for "More"
            property int at: 0
            onAllChanged: at = 0
            Layout.fillWidth: true
            columns: 4; spacing: 6
            Repeater {
                model: list.all.slice(list.at * list.per, (list.at + 1) * list.per)
                Rectangle {
                    id: item
                    required property var modelData
                    width: (list.width - 18) / 4; height: 42; radius: 3
                    color: win.cPanel; border.color: win.cLine
                    opacity: finger.pressed ? 0.6 : 1
                    Rectangle { width: 4; height: parent.height; color: win.tint(item.modelData.tint) }
                    Txt { anchors { fill: parent; leftMargin: 9; rightMargin: 3 } verticalAlignment: Text.AlignVCenter; text: item.modelData.name; font.pixelSize: 12 }
                    MouseArea {
                        id: finger
                        anchors.fill: parent; preventStealing: true
                        property bool far: false
                        onPressed: far = false
                        onPositionChanged: m => {
                            const q = mapToItem(p, m.x, m.y)
                            if (Math.hypot(m.x - width / 2, m.y - height / 2) > 34) far = true
                            if (far) p.carry = { name: item.modelData.name, tint: item.modelData.tint, x: q.x, y: q.y }
                        }
                        onCanceled: p.carry = null
                        onReleased: m => {
                            p.carry = null
                            const q = mapToItem(board, m.x, m.y)
                            if (!far) board.drop(item.modelData.what)
                            else if (board.inside(q.x, q.y)) board.drop(item.modelData.what, q.x, q.y)
                        }
                    }
                }
            }
            Btn {
                visible: list.all.length > list.fit; width: (list.width - 18) / 4; height: 42; font.pixelSize: 12
                text: "More"
                onClicked: list.at = (list.at + 1) * list.per < list.all.length ? list.at + 1 : 0
            }
        }
        Txt { visible: !synth.rigReady; text: "Reading the patch"; dim: true; Layout.alignment: Qt.AlignHCenter }
    }
    property var carry: null   // the module on its way from the list to the board
    Rectangle {
        visible: p.carry !== null; z: 5
        width: board.bw; height: board.bh; radius: 3; color: win.cPanel; border.color: win.cAccent; opacity: 0.9
        x: p.carry ? p.carry.x - width / 2 : 0; y: p.carry ? p.carry.y - height / 2 : 0
        Rectangle { width: 4; height: parent.height; color: win.tint(p.carry ? p.carry.tint : "") }
        Txt { anchors.centerIn: parent; text: p.carry ? p.carry.name : ""; font.pixelSize: 13 }
    }
    MouseArea { anchors.fill: parent; visible: sheet.visible; onClicked: sheet.close() }   // next to it = close
    Sheet {
        id: sheet
        advanced: p.advanced
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
        visible: shown && !editor.visible && !p.ask && !p.section && !p.starting
        onOpenTile: tile => editor.open(tile)
    }

    // ---- every jack, gate, button or setting as a tile
    ColumnLayout {
        anchors.fill: parent; spacing: 10
        visible: p.section !== "" && !editor.visible && !p.ask
        RowLayout {
            spacing: 12
            Btn { text: "Back"; implicitWidth: 76; onClicked: p.section = "" }
            Text {
                Layout.fillWidth: true; color: win.cText; font.pixelSize: 20; font.family: "serif"; font.italic: true
                text: ({ jacks: "All jacks", gates: "Gates", buttons: "Buttons", settings: "Settings" })[p.section] || ""
            }
        }
        Tiles {
            Layout.fillWidth: true; Layout.fillHeight: true
            tiles: synth.rigReady && p.section ? (synth.rev, synth.grid(p.section)) : []
            onTapped: tile => editor.open(tile)
        }
    }

    // ---- the templates
    ColumnLayout {
        anchors.fill: parent; spacing: 8
        visible: p.starting && !p.ask
        RowLayout {
            spacing: 12
            Btn { text: "Back"; implicitWidth: 76; onClicked: p.starting = false }
            Text { Layout.fillWidth: true; text: "Start with"; color: win.cText; font.pixelSize: 20; font.family: "serif"; font.italic: true }
        }
        Repeater {
            model: synth.templates()
            AbstractButton {
                id: t
                required property var modelData
                Layout.fillWidth: true; Layout.fillHeight: true; Layout.maximumHeight: 68; Layout.preferredHeight: 48
                onClicked: { synth.startTemplate(modelData.name); p.starting = false }
                background: Rectangle { radius: 3; color: win.cPanel; border.color: win.cLine; opacity: t.down ? 0.7 : 1 }
                contentItem: Column {
                    leftPadding: 8; topPadding: Math.max(0, (t.height - 48) / 2)
                    Txt { text: t.modelData.name; font.pixelSize: 15 }
                    Txt { width: t.width - 24; text: t.modelData.about; dim: true; font.pixelSize: 11; wrapMode: t.height > 58 ? Text.Wrap : Text.NoWrap; maximumLineCount: 2 }
                }
            }
        }
        Txt { Layout.fillWidth: true; wrapMode: Text.Wrap; dim: true; font.pixelSize: 12; text: "This replaces what is on the board. Undo brings it back." }
        Btn { text: "New patch without a name"; Layout.fillWidth: true; onClicked: { p.starting = false; synth.modified ? p.ask = "new" : synth.newPatch() } }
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

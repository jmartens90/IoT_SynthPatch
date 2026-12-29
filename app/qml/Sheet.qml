// Comes up from the bottom when you tap a block, a jack or a cable: what it is, and the few settings you
// use most. Advanced opens all of them (Editor.qml). With Advanced on in the page there is a second list:
// what each cable that goes in or out does here.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Rectangle {
    id: s
    property string node: ""    // the id of a block or a jack
    property var cable: null    // or a cable: {id, from, to}
    readonly property bool shown: node !== "" || cable !== null
    readonly property var parts: node ? (synth.rev, synth.basics(node)) : cable ? (synth.rev, synth.basics(cable.id)) : []
    readonly property bool jack: /^([gjv][1-8ab]|t3[23])$/.test(node)
    readonly property var into: jack ? (synth.rev, synth.cables().filter(c => c.to === node)) : []
    property bool advanced: false
    readonly property var ports: !advanced ? [] : node ? (synth.rev, synth.ports(node, false)) : cable ? (synth.rev, synth.ports(cable.id, true)) : []
    property bool wires: false   // that second list is open
    property int at: 0           // and which part of it: 5 lines at a time
    readonly property int per: ports.length > 5 ? 4 : 5
    onNodeChanged: { at = 0; if (jack) wires = true }
    onPortsChanged: if (at * per >= ports.length) at = 0
    readonly property bool canWire: advanced && node !== ""
    readonly property bool wiring: canWire && wires || cable !== null && advanced
    signal openTile(var tile)
    signal closed()
    function show(id) { cable = null; node = id }
    function showCable(c) { node = ""; cable = c }
    function close() { node = ""; cable = null; closed() }

    visible: shown
    height: Math.min(parent.height, inside.implicitHeight + 24)
    color: win.cPanel; border.color: win.cText; radius: 3
    MouseArea { anchors.fill: parent }   // taps don't fall through to the board

    ColumnLayout {
        id: inside
        anchors { left: parent.left; right: parent.right; top: parent.top; margins: 12 }
        spacing: 6
        RowLayout {
            spacing: 8
            Text {
                Layout.fillWidth: true; elide: Text.ElideRight
                text: (synth.rev, s.cable ? synth.nodeTitle(s.cable.from) + " to " + synth.nodeTitle(s.cable.to) : synth.nodeTitle(s.node))
                color: win.cText; font.pixelSize: 20; font.family: "serif"; font.italic: true
            }
            Btn { text: "Close"; implicitWidth: 70; implicitHeight: 38; onClicked: s.close() }
        }
        Txt {
            Layout.fillWidth: true; wrapMode: Text.Wrap; dim: true; font.pixelSize: 13; visible: text !== ""
            text: (synth.rev, s.node ? synth.about(s.node) : "")
        }
        Graph {
            readonly property bool can: /^(j[1-8]|m\d+)$/.test(s.node)
            visible: can && !s.wiring && curve.y.length > 0
            Layout.fillWidth: true; Layout.preferredHeight: 84
            curve: can ? (synth.rev, synth.curve(s.node)) : ({ y: [], parts: [] })
        }
        RowLayout {
            visible: s.canWire; spacing: 6
            Repeater {
                model: ["Settings", "Inputs and outputs"]
                Btn {
                    required property string modelData
                    required property int index
                    Layout.fillWidth: true; Layout.preferredWidth: 10; implicitHeight: 36; font.pixelSize: 13
                    text: modelData; on: s.wires === (index === 1)
                    onClicked: s.wires = index === 1
                }
            }
        }
        Txt {
            visible: s.canWire && s.wires && s.ports.length === 0
            Layout.fillWidth: true; Layout.topMargin: 6; Layout.bottomMargin: 6; wrapMode: Text.Wrap; font.pixelSize: 14
            text: "There is no cable yet. Drag one to or from this block, then choose here what it does."
        }
        Repeater {   // one line per cable
            model: s.wiring ? s.ports.slice(s.at * s.per, (s.at + 1) * s.per) : []
            Item {
                id: wire
                required property var modelData
                Layout.fillWidth: true; implicitHeight: 44
                Rectangle { width: 4; height: 38; anchors.verticalCenter: parent.verticalCenter; color: win.tint(wire.modelData.tint) }
                Txt { x: 12; width: parent.width * 0.44 - 18; text: wire.modelData.title; dim: true; font.pixelSize: 13; anchors.verticalCenter: parent.verticalCenter }
                Btn {
                    visible: wire.modelData.kind === "pick"; height: 38
                    anchors { left: parent.left; leftMargin: parent.width * 0.44; right: parent.right; verticalCenter: parent.verticalCenter }
                    text: wire.modelData.value
                    onClicked: s.openTile(wire.modelData)
                }
                Txt {   // only one thing possible
                    visible: wire.modelData.kind !== "pick"
                    x: parent.width * 0.44; width: parent.width * 0.56; horizontalAlignment: Text.AlignHCenter
                    text: wire.modelData.value; anchors.verticalCenter: parent.verticalCenter
                }
            }
        }
        Btn {
            visible: s.wiring && s.ports.length > s.per; Layout.fillWidth: true; implicitHeight: 34; font.pixelSize: 13
            text: "More (" + (s.at + 1) + " of " + Math.ceil(s.ports.length / s.per) + ")"
            onClicked: s.at = (s.at + 1) * s.per < s.ports.length ? s.at + 1 : 0
        }
        Repeater {
            model: s.wiring && !s.cable ? 0 : s.parts.length
            Item {
                id: one
                required property int index
                readonly property var tile: s.parts[index] || ({ kind: "", id: "", title: "", value: "" })
                Layout.fillWidth: true; implicitHeight: 44
                Fader {
                    anchors.fill: parent; visible: one.tile.kind === "number"
                    setting: visible ? one.tile.id : ""; title: one.tile.title
                }
                Txt { visible: one.tile.kind !== "number"; width: 88; text: one.tile.title; dim: true; font.pixelSize: 13; anchors.verticalCenter: parent.verticalCenter }
                Btn {
                    visible: one.tile.kind !== "number"; height: 38
                    anchors { left: parent.left; leftMargin: 94; right: parent.right; verticalCenter: parent.verticalCenter }
                    text: one.tile.value
                    onClicked: s.openTile(one.tile)
                }
            }
        }
        RowLayout {
            spacing: 8; Layout.topMargin: 4
            Btn {
                text: s.cable ? "Remove cable" : s.jack ? "Pull out" : "Remove"
                visible: s.cable !== null || !s.jack || s.into.length > 0
                Layout.fillWidth: true; Layout.preferredWidth: 10; implicitHeight: 42
                onClicked: {
                    const n = s.node, c = s.cable, i = s.into
                    s.close()
                    if (c) synth.cut(c.id)
                    else if (i.length) synth.cut(i[0].id)
                    else synth.removeNode(n)
                }
            }
            Btn {
                text: "Edit notes"; visible: /^q/.test(s.node)
                Layout.fillWidth: true; Layout.preferredWidth: 10; implicitHeight: 42
                onClicked: { s.close(); win.page = 3 }
            }
            Btn {
                text: "Sounds"; visible: s.node === "sm"
                Layout.fillWidth: true; Layout.preferredWidth: 10; implicitHeight: 42
                onClicked: { synth.readSounds(); s.openTile({ kind: "open", id: "sm" }) }
            }
            Btn {
                text: "Advanced"; visible: /^([jbg][1-8]|m\d+|v[ab])$/.test(s.node)
                Layout.fillWidth: true; Layout.preferredWidth: 10; implicitHeight: 42
                onClicked: s.openTile({ kind: "open", id: s.node })
            }
        }
    }
}

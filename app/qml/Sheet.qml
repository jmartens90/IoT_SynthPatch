// Comes up from the bottom when you tap a block, a jack or a cable: what it is, and the few settings you
// use most. Advanced opens all of them (Editor.qml).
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
            readonly property bool can: /^(j[1-8]|m[1-8])$/.test(s.node)
            visible: can && curve.y.length > 0
            Layout.fillWidth: true; Layout.preferredHeight: 84
            curve: can ? (synth.rev, synth.curve(s.node)) : ({ y: [], parts: [] })
        }
        Repeater {
            model: s.parts.length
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
                text: "Advanced"; visible: /^([mjbg][1-8]|v[ab])$/.test(s.node)
                Layout.fillWidth: true; Layout.preferredWidth: 10; implicitHeight: 42
                onClicked: s.openTile({ kind: "open", id: s.node })
            }
        }
    }
}

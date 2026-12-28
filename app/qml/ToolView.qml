// One of the module's tuning tools: the text of its screen, and its lines to push or change.
import QtQuick
import QtQuick.Layouts

ColumnLayout {
    id: t
    readonly property var tool: synth.tool
    readonly property var lines: tool.lines || []
    readonly property int fit: Math.max(1, Math.floor((area.height + 8) / 58))
    readonly property int pages: Math.max(1, Math.ceil(lines.length / fit))
    property int at: 0
    onPagesChanged: at = Math.min(at, pages - 1)
    spacing: 10

    RowLayout {
        spacing: 12
        Btn { text: "Close"; implicitWidth: 76; onClicked: synth.closeTool() }
        Text { text: t.tool.title || "One moment"; color: win.cText; font.pixelSize: 20; font.family: "serif"; font.italic: true; Layout.fillWidth: true; elide: Text.ElideRight }
    }
    Card {
        id: screen
        readonly property real zoom: (width - 16) / 320
        Layout.fillWidth: true; Layout.preferredHeight: Math.round(Math.max(60, (t.tool.h || 0) * zoom + 20))
        clip: true
        Repeater {
            model: t.tool.texts || []
            Text {   // [x, y, text, colour, big, right]
                required property var modelData
                readonly property var colours: ({ good: win.dark ? "#9cc08a" : "#3f6f2c", warn: win.dark ? "#d8c27a" : "#7a5f10", bad: win.dark ? "#d98f86" : "#9b3226", dim: win.cDim })
                x: 8 + modelData[0] * screen.zoom - (modelData[5] ? width : 0); y: 8 + modelData[1] * screen.zoom
                text: modelData[2]; textFormat: Text.PlainText
                color: colours[modelData[3]] || win.cText
                font.pixelSize: (modelData[4] ? 26 : 13) * screen.zoom
            }
        }
    }
    Item {
        id: area
        Layout.fillWidth: true; Layout.fillHeight: true
        Column {
            width: parent.width; spacing: 8
            Repeater {
                model: t.lines.slice(t.at * t.fit, (t.at + 1) * t.fit)
                Item {   // [name, value, 1 = change it with - and +, 0 = push]
                    id: l
                    required property var modelData
                    width: parent.width; height: 50
                    Btn { anchors.fill: parent; visible: !l.modelData[2]; text: l.modelData[0]; onClicked: synth.useTool(l.modelData[0], 0) }
                    RowLayout {
                        anchors.fill: parent; visible: !!l.modelData[2]; spacing: 8
                        Txt { text: l.modelData[0]; dim: true; Layout.fillWidth: true; Layout.preferredWidth: 10 }
                        Btn { text: "−"; implicitWidth: 50; implicitHeight: 50; font.pixelSize: 20; onClicked: synth.useTool(l.modelData[0], -1) }
                        Txt { text: l.modelData[1]; Layout.preferredWidth: 104; horizontalAlignment: Text.AlignHCenter; font.pixelSize: 14 }
                        Btn { text: "+"; implicitWidth: 50; implicitHeight: 50; font.pixelSize: 20; onClicked: synth.useTool(l.modelData[0], 1) }
                    }
                }
            }
        }
    }
    RowLayout {
        visible: t.pages > 1; spacing: 10
        Btn { text: "Previous"; enabled: t.at > 0; Layout.fillWidth: true; onClicked: t.at-- }
        Txt { text: (t.at + 1) + " of " + t.pages; dim: true }
        Btn { text: "Next"; enabled: t.at < t.pages - 1; Layout.fillWidth: true; onClicked: t.at++ }
    }
}

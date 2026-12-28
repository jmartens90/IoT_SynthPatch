// A grid of big tiles, two next to each other. As many as fit; the arrows turn the page, nothing scrolls.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ColumnLayout {
    id: t
    property var tiles: []           // [{title, value, sub, on}]
    property bool choosing: false    // a list of choices: the title is the big text
    property int at: 0
    signal tapped(var tile)

    readonly property int gap: 8
    readonly property int fit: Math.max(1, Math.floor((height + gap) / (58 + gap)))
    readonly property int rows: tiles.length <= fit * 2 ? fit : Math.max(1, Math.floor((height - 58 + gap) / (58 + gap)))
    readonly property int pages: Math.max(1, Math.ceil(tiles.length / (rows * 2)))
    readonly property int used: pages > 1 ? rows : Math.ceil(tiles.length / 2)
    property bool follow: false      // stay on the page with the choice of now, until you turn the page
    onPagesChanged: at = Math.min(at, pages - 1)
    onRowsChanged: if (follow) showOn()   // how many fit is only known when it is on the screen
    spacing: 10

    function showOn() {
        follow = true
        for (let i = 0; i < tiles.length; i++)
            if (tiles[i].on) { at = Math.floor(i / (rows * 2)); return }
        at = 0
    }

    Item {
        id: area
        Layout.fillWidth: true; Layout.fillHeight: true
        readonly property real h: Math.min(88, (height - (t.used - 1) * t.gap) / Math.max(1, t.used))
        Repeater {
            model: t.tiles.slice(t.at * t.rows * 2, (t.at + 1) * t.rows * 2)
            AbstractButton {
                padding: 0
                id: b
                required property var modelData
                required property int index
                readonly property bool lit: t.choosing && modelData.on === true
                readonly property bool faint: !t.choosing && modelData.on === false && modelData.kind === "open"
                width: (area.width - t.gap) / 2; height: area.h
                x: index % 2 * (width + t.gap); y: Math.floor(index / 2) * (height + t.gap)
                onClicked: t.tapped(modelData)
                readonly property string jack: /^j[1-8]$/.test(modelData.id || "") ? modelData.id[1] : ""
                readonly property bool socket: jack !== "" || /^[vg][1-8ab]$/.test(modelData.id || "")
                readonly property real volts: jack && synth.live.cv ? synth.live.cv[Number(jack) - 1] : 0
                background: Rectangle {
                    radius: 3; clip: true
                    color: b.lit ? win.cOn : b.faint ? win.cBand : win.cPanel
                    border.color: b.lit ? win.cOn : win.cLine
                    opacity: b.down ? 0.7 : 1
                    // the coloured edge says what kind of module it is
                    Rectangle { visible: !!b.modelData.tint; x: 0; width: 4; height: parent.height; color: win.tint(b.modelData.tint) }
                    // the voltage of now, from the middle: right = plus, left = minus
                    Rectangle {
                        visible: b.jack !== "" && !b.faint
                        height: 3; anchors { bottom: parent.bottom; bottomMargin: 1 }
                        width: Math.min(1, Math.abs(b.volts) / 10) * (parent.width / 2 - 6)
                        x: b.volts < 0 ? parent.width / 2 - width : parent.width / 2
                        color: win.tint(b.modelData.tint)
                    }
                }
                contentItem: Item {
                    Rectangle {   // a jack
                        id: hole
                        visible: b.socket; width: 20; height: 20; radius: 10
                        anchors { left: parent.left; leftMargin: 12; verticalCenter: parent.verticalCenter }
                        color: win.dark ? "#000000" : "#17150f"; border.width: 4; border.color: win.dark ? "#8a857b" : "#8f897d"
                        opacity: b.faint ? 0.45 : 1
                    }
                    Graph {
                        id: small
                        visible: !!b.modelData.curve
                        anchors { right: parent.right; rightMargin: 10; verticalCenter: parent.verticalCenter }
                        width: b.socket ? 40 : 52; height: Math.min(40, parent.height - 16)
                        curve: visible ? (synth.rev, synth.curve(b.modelData.curve)) : null
                    }
                    Column {
                        anchors { left: hole.visible ? hole.right : parent.left; right: small.visible ? small.left : parent.right; leftMargin: 12; rightMargin: 8; verticalCenter: parent.verticalCenter }
                        spacing: 1
                        Txt {
                            width: parent.width; visible: !t.choosing
                            text: b.modelData.title; font.pixelSize: 12; dim: true
                        }
                        Txt {
                            width: parent.width; font.pixelSize: 16
                            text: t.choosing ? b.modelData.title : b.modelData.value
                            color: b.lit ? win.cOnText : b.faint ? win.cDim : win.cText
                        }
                        Txt {
                            width: parent.width; font.pixelSize: 12
                            visible: !!b.modelData.sub && b.height >= 56
                            text: b.modelData.sub || ""
                            color: b.lit ? win.cOnText : win.cDim
                        }
                    }
                }
            }
        }
    }
    RowLayout {
        visible: t.pages > 1; spacing: 10
        Btn { text: "Previous"; enabled: t.at > 0; Layout.fillWidth: true; onClicked: { t.follow = false; t.at-- } }
        Txt { text: (t.at + 1) + " of " + t.pages; dim: true }
        Btn { text: "Next"; enabled: t.at < t.pages - 1; Layout.fillWidth: true; onClicked: { t.follow = false; t.at++ } }
    }
}

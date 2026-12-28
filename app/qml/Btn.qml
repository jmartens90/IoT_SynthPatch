// A button. `on` = filled with the accent colour: this is the state now.
import QtQuick
import QtQuick.Controls
Button {
    id: b
    property bool on: false
    implicitHeight: 48
    font.pixelSize: 15
    contentItem: Text {
        text: b.text; font: b.font
        color: b.on ? win.cOnAccent : win.cText
        horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }
    background: Rectangle {
        radius: 4
        color: b.on ? win.cAccent : win.cRaise
        border.color: b.on ? win.cAccent : win.cLine
        opacity: !b.enabled ? 0.45 : b.down ? 0.75 : 1
    }
}

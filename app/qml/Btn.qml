// A button. `on` = filled with ink: this is the state now.
import QtQuick
import QtQuick.Controls
Button {
    id: b
    property bool on: false
    implicitHeight: 48
    font.pixelSize: 15
    contentItem: Text {
        text: b.text; font: b.font
        color: b.on ? win.cOnText : win.cText
        horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
        fontSizeMode: Text.HorizontalFit; minimumPixelSize: 10   // a small phone: smaller letters before "Adva..."
    }
    background: Rectangle {
        radius: 3
        color: b.on ? win.cOn : win.cRaise
        border.color: b.on ? win.cOn : win.cLine
        opacity: !b.enabled ? 0.45 : b.down ? 0.75 : 1
    }
}

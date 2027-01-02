import QtQuick
import QtQuick.Controls
TextField {
    id: f
    implicitHeight: 48
    color: win.cText; placeholderTextColor: win.cDim; font.pixelSize: 16
    selectByMouse: true; selectionColor: win.cText; selectedTextColor: win.cBg
    background: Rectangle { color: win.cPanel; border.color: f.activeFocus ? win.cText : win.cLine; radius: 3 }
}

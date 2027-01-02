import QtQuick
Text {
    property bool dim: false
    color: dim ? win.cDim : win.cText
    font.pixelSize: 15
    elide: Text.ElideRight
}

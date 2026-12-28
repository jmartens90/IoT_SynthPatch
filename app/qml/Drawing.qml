// A drawing of lines (the logo, the name) from logo_svg.h, in the colour of the text.
import QtQuick
Canvas {
    id: d
    property string path
    property real wide: 100          // the size it was drawn in
    property real thick: 4           // of the lines, in that size
    property color ink: win.cText
    onInkChanged: requestPaint()
    onWidthChanged: requestPaint()
    onPaint: {
        const c = getContext("2d")
        c.reset()
        const k = width / (wide + thick * 2)
        c.scale(k, k)
        c.translate(thick, thick)
        c.strokeStyle = ink; c.lineWidth = thick; c.lineCap = "round"; c.lineJoin = "round"
        c.path = path
        c.stroke()
    }
}

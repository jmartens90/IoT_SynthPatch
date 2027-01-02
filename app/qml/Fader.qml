// One number as a line: its name, a slider, its value.
import QtQuick
import QtQuick.Controls

Item {
    id: f
    property string setting: ""
    readonly property var num: setting ? (synth.rev, synth.number(setting)) : ({ title: "", text: "", pos: 0 })
    property string title: num.title
    implicitHeight: 44
    Txt { id: name; width: 88; text: f.title; dim: true; font.pixelSize: 13; anchors.verticalCenter: parent.verticalCenter }
    Txt {
        id: value
        width: 64; horizontalAlignment: Text.AlignRight; text: f.num.text; font.pixelSize: 14
        anchors { right: parent.right; verticalCenter: parent.verticalCenter }
    }
    Slider {
        id: sl
        anchors { left: name.right; right: value.left; leftMargin: 6; rightMargin: 6 }
        height: parent.height
        onMoved: synth.slide(f.setting, value)
        Binding { target: sl; property: "value"; value: f.num.pos; when: !sl.pressed }
        background: Rectangle {
            x: sl.leftPadding; y: (sl.height - height) / 2; width: sl.availableWidth; height: 6; radius: 3; color: win.cRaise
            Rectangle { width: sl.visualPosition * parent.width; height: 6; radius: 3; color: win.cAccent }
        }
        handle: Rectangle {
            x: sl.leftPadding + sl.visualPosition * (sl.availableWidth - width); y: (sl.height - height) / 2
            width: 26; height: 26; radius: 3; color: win.cPanel; border.color: win.cAccent; border.width: 2
        }
    }
}

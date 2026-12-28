// Shown until the module is connected and knows the code.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    ColumnLayout {
        anchors { left: parent.left; right: parent.right; margins: 32; top: parent.top; topMargin: parent.height / 8 }
        spacing: 18
        Text {
            Layout.fillWidth: true
            text: synth.needCode ? "Type the code" : "Connect"
            color: win.cText; font.pixelSize: 28; font.family: "serif"
        }
        Txt {
            Layout.fillWidth: true; wrapMode: Text.Wrap; dim: true
            text: synth.needCode ? "It is on the module's screen: Menu > System > Bluetooth." : synth.linkText
        }
        TextField {
            id: code
            Layout.fillWidth: true; visible: synth.needCode
            inputMethodHints: Qt.ImhDigitsOnly; maximumLength: 6
            validator: RegularExpressionValidator { regularExpression: /[0-9]{6}/ }
            font.pixelSize: 28; font.letterSpacing: 6; horizontalAlignment: Text.AlignHCenter
            color: win.cText
            background: Rectangle { color: win.cPanel; border.color: code.activeFocus ? win.cAccent : win.cLine; radius: 4 }
            onAccepted: synth.enterCode(text)
        }
        Btn {
            Layout.fillWidth: true; visible: synth.needCode
            text: "Connect"; on: true; enabled: code.acceptableInput
            onClicked: synth.enterCode(code.text)
        }
    }
}

// Shown until the module is connected: which way, and the code that Bluetooth needs.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    readonly property bool wifi: connection.way === "wifi"
    ColumnLayout {
        anchors { left: parent.left; right: parent.right; margins: 32; top: parent.top; topMargin: 28 }
        spacing: 16
        Drawing {
            path: logoPath; Layout.alignment: Qt.AlignHCenter
            Layout.preferredWidth: Math.min(150, win.height / 5); Layout.preferredHeight: width
        }
        Text {
            Layout.fillWidth: true; horizontalAlignment: Text.AlignHCenter
            text: synth.needCode ? "Type the code" : connection.way === "" ? "How do you want to connect?" : "Connecting"
            color: win.cText; font.pixelSize: 22
        }
        RowLayout {
            Layout.fillWidth: true; spacing: 8
            Btn { Layout.fillWidth: true; Layout.preferredWidth: 1; text: "Bluetooth"; on: connection.way === "bluetooth"; onClicked: connection.use("bluetooth") }
            Btn { Layout.fillWidth: true; Layout.preferredWidth: 1; text: "WiFi"; on: wifi; onClicked: connection.use("wifi") }
        }
        Txt {
            Layout.fillWidth: true; wrapMode: Text.Wrap; dim: true; horizontalAlignment: Text.AlignHCenter
            text: synth.needCode ? "It is on the module's screen: Menu > System > Bluetooth."
                : connection.way === "" ? "Bluetooth works everywhere near the module. WiFi is faster, with the phone and the module on the same network."
                : synth.linkText
        }
        Field {
            id: code
            Layout.fillWidth: true; visible: synth.needCode
            inputMethodHints: Qt.ImhDigitsOnly; maximumLength: 6
            validator: RegularExpressionValidator { regularExpression: /[0-9]{6}/ }
            font.pixelSize: 28; font.letterSpacing: 6; horizontalAlignment: Text.AlignHCenter
            onAccepted: synth.enterCode(text)
        }
        Btn {
            Layout.fillWidth: true; visible: synth.needCode
            text: "Connect"; on: true; enabled: code.acceptableInput
            onClicked: synth.enterCode(code.text)
        }
        Field {
            id: address
            Layout.fillWidth: true; visible: wifi
            text: connection.address; placeholderText: "Address, only if it isn't found"
            inputMethodHints: Qt.ImhUrlCharactersOnly | Qt.ImhNoPredictiveText
            onAccepted: connection.use("wifi", text)
        }
        Btn {
            Layout.fillWidth: true; visible: wifi && address.text !== connection.address
            text: address.text === "" ? "Look for it" : "Use this address"; onClicked: connection.use("wifi", address.text)
        }
    }
}

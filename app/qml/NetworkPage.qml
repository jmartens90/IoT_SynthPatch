// The connection: Bluetooth or WiFi, and which network the module itself is on.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ColumnLayout {
    id: p
    property bool adding: false
    signal done()
    spacing: 10
    onVisibleChanged: { adding = false; if (visible) synth.scanWifi() }

    function back() { if (adding) adding = false; else done() }
    function add(name) { ssid.text = name; pass.text = ""; adding = true; (name ? pass : ssid).forceActiveFocus() }

    RowLayout {
        Layout.fillWidth: true
        Text { Layout.fillWidth: true; text: p.adding ? "Add a network" : "Connection"; color: win.cText; font { pixelSize: 24; family: "serif" } }
        Btn { text: "Back"; implicitWidth: 80; onClicked: p.back() }
    }

    // --- how the phone reaches the module
    RowLayout {
        visible: !p.adding; Layout.fillWidth: true; spacing: 8
        Btn { Layout.fillWidth: true; Layout.preferredWidth: 1; text: "Bluetooth"; on: connection.way === "bluetooth"; onClicked: if (!on) connection.use("bluetooth") }
        Btn { Layout.fillWidth: true; Layout.preferredWidth: 1; text: "WiFi"; on: connection.way === "wifi"; onClicked: if (!on) connection.use("wifi") }
    }

    // --- the network of the module
    Txt {
        visible: !p.adding; Layout.fillWidth: true; Layout.topMargin: 8; wrapMode: Text.Wrap
        text: synth.wifi.state === "connected" ? "The module is on " + synth.wifi.ssid + ", at " + synth.wifi.ip
            : synth.wifi.state === "off" ? "WiFi is off in the module." : synth.wifi.state ? "The module isn't on a network yet." : "This needs firmware 3.54."
    }
    Txt {
        visible: !p.adding && !!synth.wifi.state; Layout.fillWidth: true; dim: true; font.pixelSize: 13
        text: synth.wifi.busy ? "Looking around" : "Tap a network to put the module on it"
    }
    Tiles {
        visible: !p.adding; Layout.fillWidth: true; Layout.fillHeight: true
        choosing: true; tiles: synth.wifi.nets || []
        onTapped: tile => p.add(tile.title)
    }
    RowLayout {
        visible: !p.adding && !!synth.wifi.state; Layout.fillWidth: true; spacing: 8
        Btn { Layout.fillWidth: true; Layout.preferredWidth: 1; text: "Look again"; enabled: !synth.wifi.busy; onClicked: synth.scanWifi() }
        Btn { Layout.fillWidth: true; Layout.preferredWidth: 1; text: "Other network"; onClicked: p.add("") }
    }

    // --- its name and password
    Txt { visible: p.adding; text: "Name"; dim: true; font.pixelSize: 13 }
    Field { id: ssid; visible: p.adding; Layout.fillWidth: true; inputMethodHints: Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase }
    Txt { visible: p.adding; text: "Password"; dim: true; font.pixelSize: 13 }
    RowLayout {
        visible: p.adding; Layout.fillWidth: true; spacing: 8
        Field {
            id: pass; Layout.fillWidth: true
            echoMode: show.on ? TextInput.Normal : TextInput.Password
            inputMethodHints: Qt.ImhSensitiveData | Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
            onAccepted: synth.addWifi(ssid.text, text)
        }
        Btn { id: show; text: "Show"; implicitWidth: 76; onClicked: on = !on }
    }
    Btn { visible: p.adding; Layout.fillWidth: true; Layout.topMargin: 6; text: "Save and connect"; on: true; enabled: ssid.text !== ""; onClicked: synth.addWifi(ssid.text, pass.text) }
    Txt {
        visible: p.adding; Layout.fillWidth: true; Layout.topMargin: 6; wrapMode: Text.Wrap; dim: true; font.pixelSize: 13
        text: connection.way === "wifi" ? "The module leaves the network it is on now. The phone has to be on the new one too."
            : "The first time, the phone asks to pair. Type the code from the module's screen: Menu > System > Bluetooth. The password then goes over encrypted."
    }
    Item { visible: p.adding; Layout.fillHeight: true }
    Connections { target: synth; function onWifiAdded() { p.adding = false } }
}

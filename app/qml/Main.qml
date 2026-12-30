// The window: a line at the top, one of six pages, and the tabs. Every page fits: nothing scrolls.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ApplicationWindow {
    id: win
    property bool dark: false
    property int page: 0
    function showSteps(drums) { seq.drums = drums; page = 3 }
    property bool linking: false   // the page about the connection is open
    // The colours of the module's own web page
    readonly property color cBg: dark ? "#141311" : "#f4f1ea"
    readonly property color cPanel: dark ? "#1c1b18" : "#fbfaf6"
    readonly property color cRaise: dark ? "#302d27" : "#e6e1d6"
    readonly property color cLine: dark ? "#34312b" : "#cfc8ba"
    readonly property color cText: dark ? "#f1ede4" : "#17150f"
    readonly property color cDim: dark ? "#9a948a" : "#6d685e"
    readonly property color cBand: dark ? "#121110" : "#ebe7de"
    readonly property color cAccent: dark ? "#e0533f" : "#c0392b"   // the red of its cables: lines and marks
    readonly property color cOn: cText                              // a button that is on: ink
    readonly property color cOnText: cBg
    // each kind of module has its own colour, like the edges and cables on the web page
    readonly property var tints: dark
        ? ({ lfo: "#8fb0bd", env: "#c4b07a", gate: "#9dbb86", clk: "#c9b68c", pitch: "#8aa6c9", mod: "#b49cb8", fix: "#d8d3c8" })
        : ({ lfo: "#4f6d7a", env: "#7a6a3c", gate: "#5d7a4a", clk: "#8a7a5a", pitch: "#3f5f86", mod: "#6e5a73", fix: "#4a463f" })
    // the two oscillators in a graph
    readonly property var cVco: dark ? ["#e0533f", "#5f93cf"] : ["#c0392b", "#2f5f9e"]
    function tint(name) { return tints[name] || cLine }

    // main.cpp sets the size on a PC (--size); a phone uses its whole screen
    visible: true
    title: brandName
    color: cBg

    // The back button of the phone: one step up. On a page itself it puts the app in the background
    onClosing: close => {
        if (Qt.platform.os !== "android") return
        close.accepted = false
        if (synth.ready && linking) return network.back()
        const here = [null, bay, build, seq, tune, null][page]
        if (synth.ready && here && here.deep) return here.back()
        phone.toBackground()
    }

    header: Rectangle {
        height: 56; color: win.cBand
        Rectangle { width: parent.width; height: 1; anchors.bottom: parent.bottom; color: win.cLine }
        Drawing {
            id: mark
            path: logoPath; width: 34; height: 34
            anchors { left: parent.left; leftMargin: 14; verticalCenter: parent.verticalCenter }
        }
        Column {
            anchors { left: mark.right; leftMargin: 9; verticalCenter: parent.verticalCenter }
            spacing: 5
            Drawing { path: namePath; wide: nameWidth; thick: 2.4; width: Math.min(206, win.width - 172); height: width * 24.4 / 322.8 }
            Txt {
                dim: true; font.pixelSize: 13; width: 206; visible: text !== ""
                text: synth.ready ? synth.active + (synth.modified ? " *" : "") : ""
            }
        }
        Btn {   // how it is connected, and the way to change that
            visible: synth.ready; height: 34; padding: 10; font.pixelSize: 13
            anchors { right: parent.right; rightMargin: 14; verticalCenter: parent.verticalCenter }
            text: connection.way === "wifi" ? "WiFi" : "Bluetooth"; on: win.linking
            onClicked: win.linking = !win.linking
        }
    }

    ConnectPage { anchors.fill: parent; visible: !synth.ready }
    StackLayout {
        anchors { fill: parent; leftMargin: 16; rightMargin: 16; topMargin: 12; bottomMargin: 12 }
        visible: synth.ready && !win.linking
        currentIndex: win.page
        PatchPage {}
        BayPage { id: bay }
        BuildPage { id: build }
        SequencerPage { id: seq }
        TunePage { id: tune }
        HistoryPage {}
    }

    NetworkPage {
        id: network
        anchors { fill: parent; leftMargin: 16; rightMargin: 16; topMargin: 12; bottomMargin: 12 }
        visible: synth.ready && win.linking
        onDone: win.linking = false
    }

    footer: Rectangle {
        visible: synth.ready
        height: visible ? 58 : 0
        color: win.cBand
        Rectangle { width: parent.width; height: 1; color: win.cLine }
        RowLayout {
            anchors.fill: parent; spacing: 0
            Repeater {
                model: ["Patches", "Patch bay", "Build", "Sequencer", "Tune", "History"]
                AbstractButton {
                    id: tab
                    required property string modelData
                    required property int index
                    readonly property bool here: win.page === index && !win.linking
                    Layout.fillWidth: true; Layout.fillHeight: true; Layout.preferredWidth: name.implicitWidth + 8
                    onClicked: {
                        win.page = index
                        win.linking = false
                        // someone may have turned a knob on the module or on the web page
                        if (index === 2 || index === 3) synth.readPatch()
                        if (index === 1 || index === 3) synth.readBay()
                    }
                    Text {
                        id: name
                        anchors.centerIn: parent; text: tab.modelData; font.pixelSize: win.width < 380 ? 12 : 13
                        font.bold: tab.here; color: tab.here ? win.cText : win.cDim
                    }
                    Rectangle { width: parent.width; height: 3; color: win.cAccent; visible: tab.here }
                }
            }
        }
    }

    // A short message at the bottom
    Rectangle {
        id: toast
        z: 10
        anchors { horizontalCenter: parent.horizontalCenter; bottom: parent.bottom; bottomMargin: 20 }
        width: Math.min(parent.width - 32, toastText.implicitWidth + 32); height: toastText.height + 20
        radius: 3; color: win.cText; visible: false
        Text {
            id: toastText
            anchors.centerIn: parent; width: Math.min(implicitWidth, win.width - 64)
            color: win.cBg; font.pixelSize: 14; wrapMode: Text.Wrap; horizontalAlignment: Text.AlignHCenter
        }
        Timer { id: toastOff; interval: 3000; onTriggered: toast.visible = false }
    }
    Connections {
        target: synth
        function onMessage(text) { toastText.text = text; toast.visible = true; toastOff.restart() }
    }
}

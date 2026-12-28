// The window: a line at the top, one of five pages, and the tabs. Every page fits: nothing scrolls.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ApplicationWindow {
    id: win
    property bool dark: false
    property int page: 0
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
    function tint(name) { return tints[name] || cLine }

    // main.cpp sets the size on a PC (--size); a phone uses its whole screen
    visible: true
    title: brandName
    color: cBg

    // The back button of the phone: one step up, and only leave the app from a page itself
    onClosing: close => {
        const here = [null, bay, build, seq, tune][page]
        if (Qt.platform.os === "android" && synth.ready && here && here.deep) {
            close.accepted = false
            here.back()
        }
    }

    header: Rectangle {
        height: 56; color: win.cBand
        Rectangle { width: parent.width; height: 1; anchors.bottom: parent.bottom; color: win.cLine }
        Row {
            id: brand
            anchors { left: parent.left; leftMargin: 16; verticalCenter: parent.verticalCenter }
            spacing: 5
            Text { text: brandFirst; color: win.cText; font { pixelSize: 19; family: "serif"; bold: true } }
            Text { text: brandRest; color: win.cAccent; font { pixelSize: 19; family: "serif"; italic: true } }
        }
        Txt {
            anchors { left: brand.right; leftMargin: 12; right: parent.right; rightMargin: 16; verticalCenter: parent.verticalCenter }
            horizontalAlignment: Text.AlignRight; dim: true; font.pixelSize: 13
            text: synth.ready ? synth.active + (synth.modified ? " *" : "") : ""
        }
    }

    ConnectPage { anchors.fill: parent; visible: !synth.ready }
    StackLayout {
        anchors { fill: parent; leftMargin: 16; rightMargin: 16; topMargin: 12; bottomMargin: 12 }
        visible: synth.ready
        currentIndex: win.page
        PatchPage {}
        BayPage { id: bay }
        BuildPage { id: build }
        SequencerPage { id: seq }
        TunePage { id: tune }
    }

    footer: Rectangle {
        visible: synth.ready
        height: visible ? 58 : 0
        color: win.cBand
        Rectangle { width: parent.width; height: 1; color: win.cLine }
        RowLayout {
            anchors.fill: parent; spacing: 0
            Repeater {
                model: ["Patches", "Patch bay", "Build", "Sequencer", "Tune"]
                AbstractButton {
                    id: tab
                    required property string modelData
                    required property int index
                    readonly property bool here: win.page === index
                    Layout.fillWidth: true; Layout.fillHeight: true
                    onClicked: {
                        win.page = index
                        // someone may have turned a knob on the module or on the web page
                        if (index === 2 || index === 3) synth.readPatch()
                        if (index === 1 || index === 3) synth.readBay()
                    }
                    Text {
                        anchors.centerIn: parent; text: tab.modelData; font.pixelSize: 13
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

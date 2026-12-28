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
    readonly property color cAccent: dark ? "#8fb3c4" : "#2f6178"
    readonly property color cOnAccent: dark ? "#141311" : "#ffffff"

    // main.cpp sets the size on a PC (--size); a phone uses its whole screen
    visible: true
    title: "SynthPatch"
    color: cBg

    // The back button of the phone: one step up, and only leave the app from a page itself
    onClosing: close => {
        const here = [null, bay, build, seq, tune][page]
        if (Qt.platform.os === "android" && synth.ready && here && here.deep) {
            close.accepted = false
            here.back()
        }
    }

    header: Item {
        height: 60
        Text {
            anchors { left: parent.left; leftMargin: 16; verticalCenter: parent.verticalCenter }
            text: "SynthPatch"; color: win.cText
            font.pixelSize: 24; font.family: "serif"
        }
        Txt {
            anchors { right: parent.right; rightMargin: 16; verticalCenter: parent.verticalCenter }
            width: parent.width / 2; horizontalAlignment: Text.AlignRight; dim: true; font.pixelSize: 13
            text: synth.ready ? synth.active + (synth.modified ? " *" : "") : ""
        }
    }

    ConnectPage { anchors.fill: parent; visible: !synth.ready }
    StackLayout {
        anchors { fill: parent; leftMargin: 16; rightMargin: 16; bottomMargin: 12 }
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
        color: win.cPanel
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
        radius: 4; color: win.cText; visible: false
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

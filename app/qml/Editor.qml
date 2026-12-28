// What opens when you tap a tile: more tiles, a list to choose from, or a slider. Back goes one step up.
// `trail` is the way you came: the last one is on the screen, an empty trail shows the page itself.
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts

ColumnLayout {
    id: e
    property var trail: []   // [{kind, id}]
    property string group: ""
    readonly property var here: trail.length ? trail[trail.length - 1] : null
    readonly property string kind: here ? here.kind : ""
    readonly property string what: here ? here.id : ""
    readonly property bool list: kind === "pick" || kind === "several"
    readonly property var all: list ? (synth.rev, synth.choices(what)) : []
    readonly property var groups: {
        const g = []
        for (const c of all) if (c.group && g.indexOf(c.group) < 0) g.push(c.group)
        return g
    }
    readonly property var num: kind === "number" ? (synth.rev, synth.number(what)) : ({ title: "", text: "", pos: 0 })
    spacing: 10

    function open(tile) {
        if (tile.kind === "flip") return synth.flip(tile.id)
        const next = trail.concat([{ kind: tile.kind, id: tile.id }])
        if (tile.then) next.push({ kind: "pick", id: tile.then })
        trail = next
        arrive()
    }
    function openSetting(id) {   // of the drawing: the same as tapping its tile
        for (const t of synth.detail(what)) if (t.id === id) return open(t)
    }
    function back() {
        trail = trail.slice(0, -1)
        arrive()
    }
    function arrive() {   // on the group and the page of what is chosen now
        group = groups.length ? groups[0] : ""
        for (const c of all) if (c.on) group = c.group
        choicesOf.showOn()
        tilesOf.at = 0
    }

    RowLayout {
        spacing: 12
        Btn { text: "Back"; implicitWidth: 76; onClicked: e.back() }
        Text {
            Layout.fillWidth: true; elide: Text.ElideRight
            text: e.what ? (synth.rev, synth.title(e.what)) : ""
            color: win.cText; font.pixelSize: 20; font.family: "serif"; font.italic: true
        }
    }

    // how the voltage moves. Tap a piece of it to change that
    Graph {
        readonly property string who: e.kind === "open" && /^(j|m|v)[1-8ab]$/.test(e.what) ? e.what : ""
        readonly property int jack: who[0] === "j" ? Number(who[1]) : 0
        visible: who !== "" && curve.y.length > 0
        Layout.fillWidth: true; Layout.preferredHeight: Math.min(210, win.height * 0.26)
        curve: who ? (synth.rev, synth.curve(who)) : ({ y: [], parts: [] })
        full: true
        now: jack && synth.live.cv ? synth.live.cv[jack - 1] : NaN
        onTapped: id => e.openSetting(id)
    }
    // more tiles
    Tiles {
        id: tilesOf
        visible: e.kind === "open"; Layout.fillWidth: true; Layout.fillHeight: true
        tiles: e.kind === "open" ? (synth.rev, synth.detail(e.what)) : []
        onTapped: tile => e.open(tile)
    }

    // the sounds of the SD card: listen to one, or add one of this phone
    readonly property int pad: /^p[1-8]/.test(what) ? Number(what[1]) - 1 : -1
    RowLayout {
        visible: e.pad >= 0 || e.what === "sm"; spacing: 10
        Btn {
            text: "Play"; visible: e.pad >= 0 && e.kind === "open"
            Layout.fillWidth: true; Layout.preferredWidth: 10
            onClicked: synth.playSound(e.pad)
        }
        Btn {
            text: synth.sending ? "Sending" : "Add from phone"; enabled: !synth.sending
            Layout.fillWidth: true; Layout.preferredWidth: 10
            onClicked: { files.pad = e.pad; files.open() }
        }
    }
    FileDialog {
        id: files
        property int pad: -1
        title: "Choose a sound"
        nameFilters: ["Sounds (*.wav *.mp3 *.m4a *.aac *.ogg *.flac)", "All files (*)"]
        onAccepted: synth.addSound(selectedFile, pad)
    }

    // choices, in groups when there are many
    GridLayout {
        visible: e.groups.length > 1
        columns: 3; columnSpacing: 8; rowSpacing: 8
        Repeater {
            model: e.groups
            Btn {
                required property string modelData
                Layout.fillWidth: true; Layout.preferredWidth: 10; implicitHeight: 42
                text: modelData; on: e.group === modelData; font.pixelSize: 14
                onClicked: { e.group = modelData; choicesOf.showOn() }
            }
        }
    }
    Txt {
        visible: e.list && e.all.length === 0
        Layout.fillWidth: true; wrapMode: Text.Wrap; dim: true
        text: "Nothing here listens to a trigger yet. Give a CV jack an envelope first."
    }
    Tiles {
        id: choicesOf
        visible: e.list; choosing: true
        Layout.fillWidth: true; Layout.fillHeight: true
        tiles: e.groups.length > 1 ? e.all.filter(c => c.group === e.group) : e.all
        onTapped: tile => {
            const ok = synth.choose(e.what, tile.value)
            if (ok && e.kind === "pick") e.back()   // "several" stays open: you may want more than one
        }
    }

    // a number
    ColumnLayout {
        visible: e.kind === "number"; spacing: 22
        Layout.fillWidth: true; Layout.fillHeight: true
        Item { Layout.fillHeight: true }
        Text {
            Layout.alignment: Qt.AlignHCenter
            text: e.num.text; color: win.cText; font.pixelSize: 44; font.family: "serif"
        }
        Slider {
            id: sl
            Layout.fillWidth: true; implicitHeight: 64
            onMoved: synth.slide(e.what, value)
            Binding { target: sl; property: "value"; value: e.num.pos; when: !sl.pressed }
            background: Rectangle {
                x: sl.leftPadding; y: (sl.height - height) / 2; width: sl.availableWidth; height: 8; radius: 3; color: win.cRaise
                Rectangle { width: sl.visualPosition * parent.width; height: 8; radius: 3; color: win.cAccent }
            }
            handle: Rectangle {
                x: sl.leftPadding + sl.visualPosition * (sl.availableWidth - width); y: (sl.height - height) / 2
                width: 36; height: 36; radius: 3; color: win.cPanel; border.color: win.cAccent; border.width: 2
            }
        }
        RowLayout {
            spacing: 10
            Btn { text: "−"; implicitHeight: 64; font.pixelSize: 26; autoRepeat: true; Layout.fillWidth: true; onClicked: synth.nudge(e.what, -1) }
            Btn { text: "+"; implicitHeight: 64; font.pixelSize: 26; autoRepeat: true; Layout.fillWidth: true; onClicked: synth.nudge(e.what, 1) }
        }
        Item { Layout.fillHeight: true }
    }
}

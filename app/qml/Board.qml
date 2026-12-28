// The board: the jacks of the module along the edges, and in the middle the blocks you put there.
//   drag a block in from the list        or tap it in the list
//   drag from the dot under a block      or tap the dot, and then where the cable goes
//   drag a block to move it, tap it (or a cable) for its settings
// rig.h (Node, Cable) says what the ids are.
import QtQuick
import QtQuick.Controls

Item {
    id: b
    property bool advanced: false
    property string armed: ""      // a cable starts here and waits for a tap on the other end
    signal tappedNode(string id)
    signal tappedCable(var cable)

    readonly property var nodes: synth.rigReady ? (synth.rev, synth.nodes()) : []
    readonly property var cables: synth.rigReady ? (synth.rev, synth.cables()) : []
    property var saved: ({})       // where the blocks are: {id: [x, y]}, 0..1 of the free space
    readonly property bool buttons: advanced || nodes.some(n => n.id[0] === "b")

    // ---- the jacks, in the order of the panel
    readonly property int jackH: 40
    readonly property real col: width / 8
    readonly property var jacks: {
        const r = []
        for (let i = 0; i < 8; i++) {
            r.push({ id: "g" + (i + 1), name: "" + (i + 1), cx: (i + .5) * col, top: 0, w: col, out: true })
            r.push({ id: "j" + (i + 1), name: "" + (i + 1), cx: (i + .5) * col, top: height - 2 * jackH, w: col, out: false })
        }
        const low = [["va", "V/oct A", false], ["vb", "V/oct B", false], ["t32", "In L", true], ["t33", "In R", true]]
        low.forEach((j, i) => r.push({ id: j[0], name: j[1], cx: (i + .5) * width / 4, top: height - jackH, w: width / 4, out: j[2] }))
        return r
    }
    // ---- the blocks. Buttons have a row of their own under the gates
    readonly property var blocks: nodes.filter(n => n.id[0] !== "b")
    readonly property int perRow: blocks.length > 9 || [0, 1, 2, 3].some(d => blocks.filter(n => n.depth === d).length === 4) || width < 340 && blocks.length > 6 ? 4 : 3
    readonly property real bw: Math.min(112, width / perRow - 8)
    readonly property real bh: field.height > 260 ? 50 : 42
    Item { id: field; y: b.jackH + (b.buttons ? 34 : 0) + 8; width: b.width; height: b.height - y - 2 * b.jackH - 18 }

    property var moving: null      // {id, x, y}: this block follows the finger
    readonly property var spots: {  // the left top corner of every block
        const r = {}, fresh = []
        const w = width - bw, h = Math.max(1, field.height - bh)
        for (const n of blocks) {
            const p = saved[n.id]
            if (p) r[n.id] = { x: p[0] * w, y: field.y + p[1] * h }
            else fresh.push(n)
        }
        if (fresh.length === blocks.length) {
            // nothing was moved yet: a row per step from source to jack
            const rows = []
            for (let d = 0; d < 4; d++) {
                const line = fresh.filter(n => n.depth === d).sort((p, q) => (p.jack < 0 ? 3.5 : p.jack) - (q.jack < 0 ? 3.5 : q.jack))
                while (line.length) rows.push(line.splice(0, perRow))
            }
            rows.forEach((line, y) => line.forEach((n, x) => {
                r[n.id] = { x: (x + .5) * width / line.length - bw / 2, y: field.y + (rows.length < 2 ? .4 : y / (rows.length - 1)) * h }
            }))
        } else {
            for (const n of fresh) {   // the emptiest place
                let best = null, most = -1
                for (let y = 0; y <= 6; y++) for (let x = 0; x <= 6; x++) {
                    const at = { x: x / 6 * w, y: field.y + y / 6 * h }
                    let near = 1e9
                    for (const k in r) near = Math.min(near, Math.hypot((r[k].x - at.x) / 1.6, r[k].y - at.y))
                    if (near > most + 1) { most = near; best = at }
                }
                r[n.id] = best
            }
        }
        if (moving && moving.id in r) r[moving.id] = { x: moving.x, y: moving.y }
        return r
    }
    function keep() {   // from now on every block stays where it is
        const p = {}, w = width - bw, h = Math.max(1, field.height - bh)
        for (const n of blocks) p[n.id] = [spots[n.id].x / w, (spots[n.id].y - field.y) / h]
        saved = p
        synth.setPlaces(p)
    }
    function read() { saved = synth.places() }
    Connections { target: synth; function onRigChanged() { if (!b.moving) b.read() } }
    Component.onCompleted: read()

    // the ends of the cables
    function end(id, start) {
        if (id[0] === "b") return { x: (Number(id[1]) - .5) * col, y: jackH + 34, up: false }
        const s = spots[id]
        if (s) return { x: s.x + bw / 2, y: s.y + (start ? bh : 0), up: !start }
        const j = jacks.find(j => j.id === id)
        return j ? { x: j.w > col * 1.5 ? j.cx - j.w / 2 + 15 : j.cx, y: j.top ? j.top + (j.w > col * 1.5 ? 11 : 4) : jackH, up: j.top > 0 } : null
    }
    function bend(p, q) {   // [x1, y1, cx1, cy1, cx2, cy2, x2, y2]
        const d = Math.max(24, Math.min(90, Math.abs(q.y - p.y) / 2 + Math.abs(q.x - p.x) / 8))
        return [p.x, p.y, p.x, p.y + (p.up ? -d : d), q.x, q.y + (q.up ? -d : d), q.x, q.y]
    }
    function along(c, t) {
        const u = 1 - t, f = [u * u * u, 3 * u * u * t, 3 * u * t * t, t * t * t]
        return { x: f[0] * c[0] + f[1] * c[2] + f[2] * c[4] + f[3] * c[6], y: f[0] * c[1] + f[1] * c[3] + f[2] * c[5] + f[3] * c[7] }
    }
    readonly property var lines: {
        const r = []
        for (const c of cables) {
            const p = end(c.from, true), q = end(c.to, false)
            if (p && q) r.push({ cable: c, bend: bend(p, q) })
        }
        return r
    }

    // what is under the finger
    function nodeAt(x, y) {
        for (let i = blocks.length - 1; i >= 0; i--) {
            const s = spots[blocks[i].id]
            if (x >= s.x - 3 && x <= s.x + bw + 3 && y >= s.y - 3 && y <= s.y + bh + 3) return blocks[i]
        }
        return null
    }
    function dotAt(x, y) {
        for (const n of blocks) {
            const s = spots[n.id]
            if (Math.abs(x - s.x - bw / 2) < 22 && y > s.y + bh - 12 && y < s.y + bh + 20) return n.id
        }
        return ""
    }
    function jackAt(x, y) {
        if (buttons && y >= jackH && y < jackH + 34) return { id: "b" + (Math.min(7, Math.floor(x / col)) + 1), out: true }
        return jacks.find(j => Math.abs(x - j.cx) <= j.w / 2 && y >= j.top && y < j.top + jackH) || null
    }
    function targetAt(x, y) {
        const j = jackAt(x, y), n = nodeAt(x, y)
        return j ? j.id : n ? n.id : ""
    }
    function cableAt(x, y) {
        let best = null, near = 18
        for (const l of lines) for (let k = 0; k <= 24; k++) {
            const p = along(l.bend, k / 24), d = Math.hypot(p.x - x, p.y - y)
            if (d < near) { near = d; best = l.cable }
        }
        return best
    }
    function inside(x, y) { return x >= 0 && x <= width && y >= jackH && y <= height - 2 * jackH }

    property var wire: null        // {from, x, y}: the cable you are pulling
    function drop(what, x, y) {    // a new block, from the list
        const id = synth.add(what)
        if (!id || id[0] === "b") return
        if (x !== undefined) {
            moving = { id: id, x: Math.max(0, Math.min(width - bw, x - bw / 2)), y: Math.max(field.y, Math.min(field.y + field.height - bh, y - bh / 2)) }
        }
        keep()
        moving = null
    }

    Rectangle { anchors.fill: parent; color: win.cBand; border.color: win.cLine; radius: 3 }

    Txt {
        anchors.centerIn: field; width: b.width - 60; visible: synth.rigReady && b.nodes.length === 0 && !b.wire
        horizontalAlignment: Text.AlignHCenter; wrapMode: Text.Wrap; dim: true; elide: Text.ElideNone
        text: "Drag a module in here, or start with a template"
    }

    Repeater {
        model: b.jacks
        Item {
            id: j
            required property var modelData
            readonly property string who: modelData.id
            readonly property bool big: who[0] === "v" || who[0] === "t"
            readonly property bool used: b.cables.some(c => c.from === who || c.to === who)
            readonly property bool aim: b.armed !== "" && !modelData.out || !!b.wire && b.wire.over === who || b.armed === who
            x: modelData.cx - modelData.w / 2; y: modelData.top; width: modelData.w; height: b.jackH
            Rectangle {
                x: 1; y: 1; width: parent.width - 2; height: parent.height - 2; radius: 3
                color: j.aim ? win.cRaise : win.cPanel; border.color: j.aim ? win.cAccent : win.cLine
            }
            Rectangle {
                id: hole
                width: 18; height: 18; radius: 9; border.width: 4
                x: j.big ? 6 : (parent.width - width) / 2; y: j.big ? (parent.height - height) / 2 : j.modelData.top ? 4 : parent.height - height - 4
                color: win.dark ? "#000000" : "#17150f"; border.color: j.used ? win.cAccent : win.dark ? "#8a857b" : "#8f897d"
            }
            Txt {
                font.pixelSize: j.big ? 12 : 11; dim: !j.used
                x: j.big ? 28 : 0; width: parent.width - x; horizontalAlignment: j.big ? Text.AlignLeft : Text.AlignHCenter
                y: j.big ? (parent.height - height) / 2 : j.modelData.top ? 23 : 3
                text: (j.big ? "" : j.modelData.top ? "CV " : b.col > 44 ? "Gate " : "G ") + j.modelData.name
            }
        }
    }
    Repeater {
        model: b.buttons ? 8 : 0
        Rectangle {
            id: k
            required property int index
            readonly property string who: "b" + (index + 1)
            readonly property bool used: b.cables.some(c => c.from === who)
            x: index * b.col + 3; y: b.jackH + 3; width: b.col - 6; height: 28; radius: 3
            color: b.armed === who ? win.cRaise : win.cPanel; border.color: used || b.armed === who ? win.cAccent : win.cLine
            Txt { anchors.centerIn: parent; text: "Btn " + (k.index + 1); font.pixelSize: 11; dim: !k.used }
        }
    }

    Canvas {
        id: sheet
        anchors.fill: parent
        readonly property var data: [b.lines, b.wire, win.dark, width, height]
        onDataChanged: requestPaint()
        onPaint: {
            const g = getContext("2d")
            g.reset()
            const draw = (c, ink, wide) => {
                g.strokeStyle = ink; g.lineWidth = wide; g.lineCap = "round"
                g.beginPath(); g.moveTo(c[0], c[1]); g.bezierCurveTo(c[2], c[3], c[4], c[5], c[6], c[7]); g.stroke()
            }
            for (const l of b.lines) { draw(l.bend, win.cBand, 6); draw(l.bend, win.tint(l.cable.tint), 3) }
            if (b.wire) {
                const p = b.end(b.wire.from, true)
                if (p) draw(b.bend(p, { x: b.wire.x, y: b.wire.y, up: !p.up }), win.cAccent, 3)
            }
        }
    }

    Repeater {
        model: b.blocks
        Item {
            id: n
            required property var modelData
            readonly property var at: b.spots[modelData.id] || ({ x: 0, y: 0 })
            readonly property bool over: !!b.wire && b.wire.over === modelData.id
            x: at.x; y: at.y; width: b.bw; height: b.bh
            Rectangle {
                anchors.fill: parent; radius: 3; clip: true
                color: win.cPanel
                border.color: n.over || b.armed !== "" && n.modelData.in || b.armed === n.modelData.id ? win.cAccent : win.dark ? "#5a554b" : "#a59d8d"
                Rectangle { x: 0; width: 4; height: parent.height; color: win.tint(n.modelData.tint) }
                Txt {
                    id: name
                    x: 10; width: parent.width - 14; y: n.modelData.curve || n.modelData.sub ? 4 : (parent.height - height) / 2
                    text: n.modelData.title; font.pixelSize: b.bw < 90 ? 12 : 13
                }
                Graph {
                    visible: !!n.modelData.curve
                    x: 10; y: name.y + name.height + 1; width: parent.width - 18; height: parent.height - y - 9
                    curve: visible ? (synth.rev, synth.curve(n.modelData.curve)) : null
                }
                Txt { visible: !n.modelData.curve; x: 10; y: name.y + name.height; width: parent.width - 14; text: n.modelData.sub; dim: true; font.pixelSize: 11 }
            }
            Rectangle {   // in
                visible: n.modelData.in; width: 10; height: 10; radius: 5; x: (parent.width - width) / 2; y: -5
                color: win.cBand; border.width: 2; border.color: win.dark ? "#8a857b" : "#8f897d"
            }
            Rectangle {   // out: pull a cable from here
                width: 16; height: 16; radius: 8; x: (parent.width - width) / 2; y: parent.height - 8
                color: b.armed === n.modelData.id ? win.cAccent : win.cText; border.width: 3; border.color: win.cBand
            }
        }
    }

    MouseArea {
        anchors.fill: parent
        preventStealing: true
        property string kind: ""   // what the finger went down on: "wire" "block" "jack" ""
        property string who: ""
        property point from: Qt.point(0, 0)
        property point grip: Qt.point(0, 0)
        property bool far: false
        onPressed: m => {
            from = Qt.point(m.x, m.y); far = false
            const j = b.jackAt(m.x, m.y), dot = j ? "" : b.dotAt(m.x, m.y), n = j || dot ? null : b.nodeAt(m.x, m.y)
            kind = j ? (j.out ? "wire" : "jack") : dot ? "wire" : n ? "block" : ""
            who = j ? j.id : dot ? dot : n ? n.id : ""
            if (n) grip = Qt.point(m.x - b.spots[n.id].x, m.y - b.spots[n.id].y)
        }
        onPositionChanged: m => {
            if (!far && Math.hypot(m.x - from.x, m.y - from.y) < 9) return
            far = true
            if (kind === "wire") { b.armed = ""; b.wire = { from: who, x: m.x, y: m.y, over: b.targetAt(m.x, m.y) } }
            if (kind === "block") b.moving = { id: who, x: Math.max(0, Math.min(b.width - b.bw, m.x - grip.x)), y: Math.max(field.y, Math.min(field.y + field.height - b.bh, m.y - grip.y)) }
        }
        onCanceled: { b.wire = null; b.moving = null }
        onReleased: m => {
            if (far) {
                const to = kind === "wire" ? b.targetAt(m.x, m.y) : ""
                b.wire = null
                if (b.moving) { b.keep(); b.moving = null }
                if (to && to !== who) synth.plug(who, to)
                return
            }
            if (b.armed) {
                const to = b.targetAt(m.x, m.y), start = b.armed
                b.armed = ""
                if (to === start) b.tappedNode(to)   // the same one twice: its settings
                else if (to) synth.plug(start, to)
                return
            }
            if (kind === "wire") b.armed = who
            else if (who) b.tappedNode(who)
            else {
                const c = b.cableAt(m.x, m.y)
                if (c) b.tappedCable(c)
            }
        }
    }
    Rectangle {
        visible: b.armed !== ""
        anchors { horizontalCenter: parent.horizontalCenter; bottom: parent.bottom; bottomMargin: 2 * b.jackH + 4 }
        width: tip.implicitWidth + 20; height: 26; radius: 3; color: win.cText
        Text { id: tip; anchors.centerIn: parent; color: win.cBg; font.pixelSize: 13; text: "Tap where the cable goes" }
    }
}

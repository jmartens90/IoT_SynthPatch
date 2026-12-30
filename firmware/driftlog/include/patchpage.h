// patchpage.h - the /patch web page (v3.10): a rack of modules with knobs, a patch-cable view,
// a piano-roll sequencer, songs (.mid import) and patches as cards.
//
// It is one HTML file with the CSS and JavaScript inside, stored in the flash (PROGMEM) and sent
// as it is. Everything runs in the browser; the module only answers the REST API in webpatch.cpp:
//   GET  /api/patch            all settings of the sound as JSON {"name","modified","values":{...}}
//   POST /api/patch?a=1&b=2    change settings (one or more at once)
//   GET  /api/patch/choices    the names for every choice ("out.mode": ["Off","LFO",...])
//   GET  /api/status           live values: CV volts, gates, sequencer step, last MIDI CC ...
//
// How the knobs work: drag up/down (Shift = fine), mouse wheel, double-click = type a value.
// While you turn, the new value goes to the module about 10x a second, so you hear it at once.
#pragma once
#include "logo_svg.h"
#include <pgmspace.h>

namespace patchpage {

const char PAGE[] PROGMEM = R"HTML(<!doctype html>
<html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>)HTML" BRAND_NAME R"HTML(</title>
<style>
/* SynthPatch's own look (v3.15): warm off-white paper with crisp black ink, one accent (cable red),
   muted colours only where they mean something (the module type), 1px borders and small radii,
   a serif for headings, LED-segment sliders. Dark mode: warm near-black with the same rules. */
:root{--bg:#f4f1ea;--panel:#fbfaf6;--panel2:#ebe7de;--raise:#e6e1d6;--raise2:#d8d2c5;--line:#cfc8ba;--txt:#17150f;--dim:#6d685e;
 --hi:#c0392b;--lfo:#4f6d7a;--env:#7a6a3c;--gate:#5d7a4a;--clk:#8a7a5a;--pitch:#3f5f86;--mod:#6e5a73;--fix:#4a463f;--off:#a49e92;
 --seg:#ddd7cb;--jack:#17150f;--ring:#8f897d;--grid:#ddd7cb;--cell:#efebe3;--cell2:#e2ddd2;--root:#efe0da;--rootoff:#dfd2cc;--now:#e3ded3;
 --note:#17150f;--noteoff:#8f897d;--notenow:#c0392b;--bad:#b03a2e;--good:#3f7a3a;--shadow:transparent;--v1:#c0392b;--v2:#2a62b0;
 --serif:Georgia,"Iowan Old Style","Palatino Linotype","Times New Roman",serif}
:root[data-theme=dark]{--bg:#141311;--panel:#1c1b18;--panel2:#121110;--raise:#26241f;--raise2:#302d27;--line:#34312b;--txt:#f1ede4;--dim:#9a948a;
 --hi:#e0533f;--lfo:#8fb0bd;--env:#c4b07a;--gate:#9dbb86;--clk:#c9b68c;--pitch:#8aa6c9;--mod:#b49cb8;--fix:#d8d3c8;--off:#6e6a62;
 --seg:#2e2b26;--jack:#000;--ring:#8a857b;--grid:#2e2b26;--cell:#1f1e1a;--cell2:#191815;--root:#2a201d;--rootoff:#221b19;--now:#2b2924;
 --note:#f1ede4;--noteoff:#77726a;--notenow:#e0533f;--bad:#ff8a7a;--good:#9dbb86;--shadow:transparent;--v1:#e0533f;--v2:#5a8fd6}
*{box-sizing:border-box}
body{font:13px "Segoe UI",ui-sans-serif,system-ui,sans-serif;margin:0;background:var(--bg);color:var(--txt);user-select:none}
header{padding:0 18px;background:var(--panel2);border-bottom:1px solid var(--line);display:flex;gap:18px;align-items:stretch;flex-wrap:wrap;position:sticky;top:0;z-index:20;min-height:48px}
h1{margin:0;align-self:center;white-space:nowrap;line-height:1})HTML" BRAND_CSS R"HTML(
h2{font:italic 400 17px var(--serif);margin:22px 0 10px;color:var(--txt)}
nav{display:flex;gap:4px;align-items:center}nav a{color:var(--dim);text-decoration:none;padding:6px 12px;border-radius:3px}
nav a.on{color:var(--txt);box-shadow:inset 0 -2px 0 var(--hi)}nav a:hover:not(.on){color:var(--txt)}
#pname{margin-left:auto;display:flex;gap:8px;align-items:center}
#themeBtn,#liveBtn{align-self:center;border-radius:3px;padding:5px 12px}
#liveBtn.on{border-color:var(--hi);color:var(--hi)}
main{padding:6px 18px 40px}section{scroll-margin-top:60px}
button,select,input{background:var(--raise);color:var(--txt);border:1px solid var(--line);border-radius:3px;padding:6px 10px;font:inherit}
progress{accent-color:var(--txt)}button{cursor:pointer}button:hover{background:var(--raise2)}button.pri{background:var(--txt);border-color:var(--txt);color:var(--bg);font-weight:700}button.pri:hover{filter:brightness(1.1)}
button.bad{color:var(--bad)}input{width:80px}select{cursor:pointer}
.hint{color:var(--dim);font-size:12px}.row{display:flex;flex-wrap:wrap;gap:6px;align-items:center;margin:6px 0}
/* ---- rack: each module is a panel with a coloured edge and two screws */
.rack{display:flex;flex-wrap:wrap;gap:10px}
.rackwrap{display:grid;grid-template-columns:1fr 264px;gap:18px;align-items:start}
.side{display:flex;flex-direction:column;gap:0;border:1px solid var(--line);background:var(--panel);position:sticky;top:60px}
.side .mod{width:auto;border:0;border-bottom:1px solid var(--line);border-radius:0;background:none}
.side .mod:last-child{border-bottom:0}
@media(max-width:900px){.rackwrap{grid-template-columns:1fr}.side{position:static}}
.mod{width:232px;background:var(--panel);border:1px solid var(--line);border-radius:3px;padding:12px 12px 12px 16px;position:relative;overflow:hidden}
.mod .bar{position:absolute;left:0;top:0;bottom:0;width:4px;background:var(--c)}
.mh{display:flex;align-items:center;gap:8px;padding-right:12px}.mh b{font:700 16px var(--serif)}.mh .rng{color:var(--dim);font-size:11px;margin-left:auto}
.led{width:9px;height:9px;border-radius:50%;background:var(--raise2);display:inline-block;flex:none}
.led.on{background:var(--c,var(--gate))}
.modes{display:flex;flex-wrap:wrap;gap:3px;margin:10px 0}
.chip{font-size:11px;padding:3px 7px;background:var(--raise);color:var(--dim);cursor:pointer;flex:1 1 auto;text-align:center;border-radius:3px}
.chip:hover{color:var(--txt)}.chip.on{background:var(--panel2);color:var(--c,var(--hi));box-shadow:inset 0 0 0 1px var(--c,var(--hi));font-weight:700}
.scope{width:100%;height:58px;background:var(--panel2);display:block;border-radius:3px}
.knobs{display:flex;flex-direction:column;gap:9px;margin-top:10px}
.steps{display:flex;gap:2px;margin-top:8px}.steps i{flex:1;height:10px;border:1px solid var(--line);border-radius:2px}.steps i.on{background:var(--c)}
/* LED-segment slider: unlit segments, lit ones in the module colour, a thin bar as the handle */
.sld{display:grid;grid-template-columns:54px 1fr 64px;align-items:center;gap:8px;cursor:ew-resize;touch-action:none}
.sld .l{font-size:11px;color:var(--dim)}.sld .v{font:11px ui-monospace,Consolas,monospace;text-align:right}
.sld .tr{position:relative;height:14px}
.sld .tr::before{content:"";position:absolute;left:0;right:0;top:3px;height:8px;background:repeating-linear-gradient(90deg,var(--seg) 0 5px,transparent 5px 7px)}
.sld .fill{position:absolute;top:3px;height:8px;background:repeating-linear-gradient(90deg,var(--c,var(--hi)) 0 5px,transparent 5px 7px)}
.sld .th{position:absolute;top:0;width:3px;height:14px;border-radius:1px;background:var(--txt);margin-left:-1px}
.sld:hover .th{width:5px;margin-left:-2px}
.trig{display:flex;align-items:center;gap:6px;margin-top:10px;font-size:11px;color:var(--dim)}.trig select{flex:1;min-width:0;font-size:12px;padding:4px}
.cables{margin-top:8px;display:flex;flex-direction:column;gap:3px}
.cab{font-size:11px;background:var(--panel2);border-left:3px solid var(--mod);padding:4px 6px;cursor:pointer;border-radius:3px}
.jack{margin-top:12px;display:flex;align-items:center;gap:8px;font-size:11px;color:var(--dim)}
.hole{width:16px;height:16px;border-radius:50%;background:var(--jack);border:3px solid var(--ring);flex:none}
.meter{flex:1;height:6px;background:var(--panel2);position:relative;overflow:hidden;border-radius:3px}.meter i{position:absolute;top:0;bottom:0;background:var(--c)}
.shapes{display:flex;gap:3px}.shapes svg{width:30px;height:20px;background:var(--raise);cursor:pointer;border-radius:3px}
.shapes svg path{stroke:var(--dim)!important}.shapes svg.on{background:var(--panel2);box-shadow:inset 0 0 0 1px var(--c,var(--hi))}.shapes svg.on path{stroke:var(--c,var(--hi))!important}
.small{font-size:11px}.tog{cursor:pointer;flex:0 0 auto}
/* ---- patch view */
#pv{width:100%;background:var(--panel2);display:block;touch-action:none;border-radius:3px;border:1px solid var(--line)}
.blk rect.b{fill:var(--panel);stroke:var(--line)}.blk text{fill:var(--txt);font-size:12px}.blk text.t{font-weight:800;letter-spacing:2px;font-size:11px;fill:var(--dim)}
.port{cursor:crosshair}.port circle.o{fill:var(--jack);stroke:var(--ring);stroke-width:2}.port:hover circle.o{stroke:var(--txt)}
.port.ok circle.o{stroke:var(--hi);stroke-width:3}.port text{font-size:11px;fill:var(--dim)}
.cable{fill:none;stroke-width:3;stroke-linecap:round;opacity:.8;cursor:pointer}#pv.foc #cabs .cable{opacity:.12}#pv.foc #cabs .cable.on{opacity:1;stroke-width:4}#cabtop .cable{opacity:.95;stroke-width:4}.cable:hover,.cable.sel{stroke-width:7;opacity:1}
.cable.fixed{stroke:var(--ring);stroke-width:2;stroke-dasharray:4 5;opacity:.6}.cable.fixed:hover,.cable.fixed.sel{stroke-width:5;opacity:1}
.mblk{cursor:grab}.mblk:hover rect.b{fill:var(--raise)}.mblk.drag{cursor:grabbing;opacity:.85}
.palette{display:flex;flex-wrap:wrap;gap:6px;margin:6px 0}.palette span{border:1px solid var(--line);border-left:4px solid var(--c);border-radius:3px;padding:5px 10px;cursor:grab;font-size:13px;background:var(--panel);user-select:none}
.pg{display:flex;flex-wrap:wrap;gap:6px;align-items:center;margin-right:18px}.pg b{font-size:12px;color:var(--dim);font-weight:600}.palette span:hover{border-color:var(--txt);border-left-color:var(--c)}.panelrow{fill:var(--panel2);stroke:var(--line)}
#pop{position:fixed;z-index:50;background:var(--panel);border:1px solid var(--txt);border-radius:3px;padding:14px;display:none;min-width:250px}
h3.lnk,.lnk{cursor:pointer}
.gr{width:100%;display:block}.gr text{fill:var(--dim);font-size:12px}.gtip{display:none;position:absolute;pointer-events:none;background:var(--panel);border:1px solid var(--line);border-radius:3px;padding:6px 9px;font-size:12px;white-space:nowrap}.gtip i{display:inline-block;width:10px;height:3px;margin-right:6px;vertical-align:middle}
#detail{position:fixed;inset:0;z-index:60;background:rgba(0,0,0,.45);display:none;overflow:auto}#detail .dbox{max-width:760px;margin:60px auto;background:var(--panel);border:1px solid var(--txt);border-radius:3px;padding:18px 22px}
#detail table{width:100%;border-collapse:collapse}#detail td{padding:5px 6px;border-bottom:1px solid var(--line);vertical-align:top}#detail td.k{white-space:nowrap;font-weight:700;width:110px}#detail pre{max-height:260px;overflow:auto;font-size:12px}
#pop .x{position:absolute;right:10px;top:6px;cursor:pointer;color:var(--dim);font-size:16px}
#toast{position:fixed;bottom:18px;left:50%;transform:translateX(-50%);background:var(--txt);color:var(--bg);padding:8px 16px;font-weight:700;display:none;z-index:60;border-radius:3px}
/* ---- rack in the order of the front panel */
.lbl{font-size:11px;letter-spacing:2px;color:var(--dim);margin:14px 0 5px}
.pscroll{overflow-x:auto}.r8{display:grid;grid-template-columns:repeat(8,minmax(124px,1fr));gap:6px;min-width:1040px}
.r4{display:grid;grid-template-columns:repeat(auto-fit,minmax(250px,1fr));gap:8px}.r4 .mod,.ed .mod{width:auto}
.cell{background:var(--panel);border:1px solid var(--line);border-radius:3px;padding:8px;min-width:0;font-size:11px;color:var(--dim)}
.cell select{width:100%;font-size:11px;padding:4px;margin-top:6px}.cell .top{display:flex;align-items:center;gap:6px;color:var(--txt);font-weight:700}
.pbtn{width:26px;height:22px;border:1px solid var(--ring);border-radius:3px;background:var(--raise2);display:grid;place-items:center;font-size:11px}.pbtn.on{background:var(--hi);color:var(--bg)}
.cvc{border-top:4px solid var(--c);cursor:pointer}.cvc:hover{border-color:var(--txt);border-top-color:var(--c)}.cvc.sel{box-shadow:0 0 0 1px var(--txt);border-color:var(--txt);border-top-color:var(--c)}
.cvc .scope{height:44px;margin-top:6px}.cvc .sum{min-height:28px;margin:6px 0 0;overflow-wrap:anywhere}
.ed{margin-top:8px}.ed .mod{padding-top:14px}.ed .knobs{display:grid;grid-template-columns:repeat(auto-fit,minmax(270px,1fr));gap:9px 26px}
.ed .scope{height:90px}.ed .trig{display:inline-flex;margin-right:18px}
/* ---- the sequencers, in a window over the page */
#seqdlg{position:fixed;inset:0;z-index:40;background:rgba(0,0,0,.45);display:none;overflow:auto}
#seqdlg .wide{max-width:1180px;margin:24px auto;background:var(--panel2);border:1px solid var(--txt);border-radius:3px;padding:14px 18px}
.dlgtop{display:flex;gap:12px;align-items:center;margin-bottom:12px}.dlgtop .seg{flex:1;max-width:560px}
/* ---- patch list */
.setl{background:var(--panel);border:1px solid var(--line);border-radius:3px;padding:12px 14px;margin:12px 0}
.setl ol{list-style:none;margin:8px 0;padding:0;display:flex;flex-wrap:wrap;gap:6px}
.setl li{display:flex;align-items:center;gap:6px;border:1px solid var(--line);border-radius:3px;padding:4px 6px 4px 10px;background:var(--panel2)}.setl li.act{border-color:var(--hi);box-shadow:inset 0 0 0 1px var(--hi)}
.setl li button{padding:2px 7px}.setl li i{font:italic 15px var(--serif);color:var(--dim)}
/* ---- sequencer grid */
.seqtop{background:var(--panel);border:1px solid var(--line);border-radius:3px;padding:12px 14px;display:flex;flex-direction:column;gap:10px}
.cell .sld{grid-template-columns:30px 1fr 38px;gap:5px;margin-top:6px}
.seqtop .sld{grid-template-columns:90px 1fr 80px;max-width:none}
.seg{display:flex;gap:3px;flex-wrap:wrap}.seg span{flex:1;text-align:center;padding:5px 4px;background:var(--raise);color:var(--dim);cursor:pointer;font-size:12px;border-radius:3px}
.seg span{white-space:nowrap}.seg span:hover{color:var(--txt)}.seg span.on{background:var(--panel2);color:var(--hi);box-shadow:inset 0 0 0 1px var(--hi);font-weight:700}
.seqrow{display:flex;gap:14px;flex-wrap:wrap;align-items:center}.seqrow>div{display:flex;align-items:center;gap:8px}.seqrow label{font-size:11px;color:var(--dim)}
#roll2{width:100%;height:470px;display:block;margin-top:6px;cursor:pointer;touch-action:none;border-radius:3px}
/* ---- drum sequencer grid */
.dgrid{display:grid;gap:3px;margin-top:12px;touch-action:none;user-select:none}.dgrid .nm{font-size:12px;white-space:nowrap;overflow:hidden;text-overflow:ellipsis;align-self:center;padding-right:8px}
.dgrid i{height:26px;border-radius:2px;background:var(--raise2);cursor:pointer}.dgrid i.b{background:var(--raise)}.dgrid i.on{background:var(--pitch)}.dgrid i:hover{outline:1px solid var(--txt)}
#recBtn.rec{background:var(--bad);color:#fff;border-color:var(--bad)}
/* ---- cards */
.cats{display:flex;gap:3px;flex-wrap:wrap;margin:6px 0 12px}
.cards{display:grid;grid-template-columns:repeat(auto-fill,minmax(250px,1fr));gap:10px}
.card{background:var(--panel);border:1px solid var(--line);border-radius:3px;padding:12px;position:relative}
.card.act{box-shadow:inset 0 0 0 2px var(--hi)}.card h3{margin:0 0 4px;font:700 17px var(--serif)}
.card .cat{font-size:10px;letter-spacing:2px;color:var(--hi);text-transform:uppercase}
.cables>div{display:flex;flex-wrap:wrap;gap:4px 18px;margin-bottom:12px;font-size:13px}.cables p{margin:0 0 6px}.cables .open{color:var(--dim)}
.card .mini,#detail .mini{display:flex;gap:3px;margin:8px 0}.card .mini div,#detail .mini div{flex:1;height:38px;background:var(--panel2);display:flex;flex-direction:column;align-items:center;justify-content:center;font-size:9px;border-bottom:3px solid var(--c);border-radius:3px}
.card .mini div svg,#detail .mini div svg{width:22px;height:16px}
.card .vo{display:flex;gap:6px;font-size:11px;color:var(--dim);margin:6px 0}.card .vo b{color:var(--txt);font-weight:600}
.card .btns{display:flex;gap:4px;flex-wrap:wrap;margin-top:10px}.card .btns select{max-width:92px;font-size:12px}
.card p{margin:4px 0;font-size:12px;color:var(--txt);opacity:.85}
.grp-h{font:italic 400 17px var(--serif);color:var(--txt);margin:20px 0 8px;border-bottom:1px solid var(--line);padding-bottom:4px}
canvas#roll{width:100%;background:var(--panel2);border-radius:3px}.bad{color:var(--bad)}.ok{color:var(--good)}
table{border-collapse:collapse}td{padding:4px 10px 4px 0}
#clipDrop{border:2px dashed var(--grid);border-radius:3px;padding:22px;text-align:center;line-height:2;margin:10px 0}.cliptab{width:100%}.cliptab td{padding:7px 10px 7px 0;vertical-align:top}
</style></head><body>
<header><h1>)HTML" BRAND_SVG R"HTML(</h1>
<nav><a href="#rack" id="track">Rack</a><a href="#cables" id="tcables">Patch cables</a><a href="#patches" id="tpatches">Patches</a><a href="#tools" id="ttools">Tools</a><a href="/">Drift log</a></nav>
<button id="runBtn" style="align-self:center" onclick="runSeq()" title="Stops or starts the clock: both sequencers, the drums and everything that follows the clock">Stop</button><div id="pname"></div><button id="liveBtn" onclick="setLive(!LIVE)" title="Live LEDs and meters cost WiFi traffic; that can click in the sound of the samples"></button><button id="themeBtn" onclick="setTheme(document.documentElement.dataset.theme=='light'?'dark':'light')"></button></header>
<main>
<section id="rack">
 <div class="lbl">BUTTONS</div><div class="pscroll"><div class="r8" id="rBtn"></div></div>
 <div class="lbl">GATE IN</div><div class="pscroll"><div class="r8" id="rGate"></div></div>
 <div class="lbl">CV OUT &mdash; click one to set it up below</div><div class="pscroll"><div class="r8" id="rCv"></div></div>
 <div class="ed" id="ed"></div>
 <div class="row" style="margin-top:16px;gap:14px"><span class="lbl" style="margin:0">V/OCT OUT (16 BIT) AND AUDIO IN</span>
  <span class="row" style="margin:0">SW3 on the panel is at <span class="seg"><span id="sw30" onclick="setSw3(0)">0..10 V</span><span id="sw31" onclick="setSw3(1)">&minus;5..+5 V</span></span></span>
  <span class="hint">The module can't sense this switch: set it here to match.</span>
  <span class="row" style="margin:0" title="Moves the notes of the sequencers and MIDI by whole octaves, for an oscillator that plays too low or too high. Not part of a patch.">V/oct octave: A <select id="oct0" onchange="setOct(0,this.value)"></select> B <select id="oct1" onchange="setOct(1,this.value)"></select></span>
  <span class="row" id="zrow" style="margin:0" title="The note at 0 V. Tune the oscillator to it. Belongs to the oscillator, not to a patch.">0 V note: A <select id="zn0" onchange="setZero(0,this.value)"></select> B <select id="zn1" onchange="setZero(1,this.value)"></select></span>
  <span class="row" id="lrow" style="margin:0" title="Corrects every note with the table from the piano sweep">Note correction: A <select id="ln0" onchange="setLin(0,this.value)"></select> B <select id="ln1" onchange="setLin(1,this.value)"></select></span></div>
 <div class="r4" id="rIo"></div>
 <div id="rSmp"></div>
 <div class="row" style="margin-top:16px"><button id="advBtn" onclick="setAdv(!ADV)"></button><span class="hint">two sequencers, clock and MIDI</span></div>
 <div class="r4" id="rAdv"></div>
 <p class="hint">Sliders: drag or click (Shift = fine), mouse wheel, double-click to type a value. Every change plays at once; "Save" keeps it in the patch.</p>
</section>
<section id="cables">
 <h2>Laid out like the module: buttons and gate jacks on top, CV and V/oct jacks at the bottom. In between you put the modules you want.</h2>
 <div class="row" style="margin:12px 0 4px"><button id="undoBtn" onclick="undo()" disabled title="Ctrl+Z">Undo</button><button onclick="startTpl('Empty')">Clear</button><button onclick="tidy()" title="puts every module near what it is connected to">Tidy up</button>
  <span id="loadBox" class="hint small" title="How much of its time the module needs to work out all CVs. Over 100 % the CVs move in bigger steps and rhythms can lag"></span>
  <select id="tplSel" title="takes everything out and puts a ready start in" onchange="if(this.value)startTpl(this.value);this.value=''"></select></div>
 <div class="palette" id="palette"></div>
 <p class="hint small">Drag a function from this bar into the space (or click it) to add a module. Drag a module's title to move it, click it to set it up. Point at a module, a dot or a cable to see only its own cables.
 Drag from an output (a dot on the right or bottom of a block) to an input to patch a cable; click a cable to change or remove it.
 A gate or button can also go into a module's "mod" input: it then switches a value (an LFO rate, an envelope time...).</p>
 <svg id="pv" viewBox="0 0 1240 1120"></svg>
 <p class="hint">Sand = gate/trigger, steel blue = pitch, plum = modulation (slider value + amount &times; source), a module's colour = it plays a jack.
 Each module has inputs <b>trig</b>, <b>retrig</b> (restart now) and <b>mod</b>, and outputs <b>out</b>, <b>inv</b> (inverted), <b>EOR</b> (end of rise) and <b>EOC</b> (end of cycle).
 EOC &rarr; trig of the next module makes a chain; EOC &rarr; its own trig makes it loop. Any output can play any CV jack.
 Click a cable to change or remove it, click a module to set it. A new module has no cables: patch a gate, button or clock into its <b>trig</b> and its <b>out</b> to any CV jack, or only into other modules (internal). S&amp;H: every trigger holds a random voltage, or the signal you patch into its <b>in</b>.
 The first Drum pattern module has four more outputs along its bottom: patch them into the pads of Drum samples.</p>
</section>
<section id="patches">
 <div class="row" style="margin-top:12px"><input id="newName" placeholder="name" style="width:180px"> <select id="newCat" title="type"></select> <select id="newSty" title="patching style"></select>
  <button class="pri" onclick="save($('newName').value,$('newCat').value,$('newSty').value)">Save current as</button>
  <button onclick="newPatch()">New (empty)</button>
  <button onclick="dlAll()">Download all</button>
  <label class="hint">Upload patch files <input type="file" id="up" multiple accept=".txt" style="width:auto"></label></div>
 <div class="setl"><b>Patch list</b> <span class="hint">The Next patch and Previous patch buttons walk through this list in this order. Empty = through all patches.</span>
  <ol id="setl"></ol>
  <div class="row"><button onclick="stepPatch(-1)">&#8592; Previous</button><button class="pri" onclick="stepPatch(1)">Next &#8594;</button>
   <button onclick="saveList([])">Empty the list</button>
   <span class="hint">panel button for "Next patch"</span><select id="nextBtn" onchange="setNextBtn(+this.value)"></select></div></div>
 <div class="row"><span class="hint">Sort by</span><div class="seg" id="sortBy"></div></div>
 <div class="seg cats" id="cats"></div>
 <div id="plist"></div>
 <p class="hint">A patch = the modules, their gates and cables, the V/oct jacks, MIDI, clock and sequencer. Screen, WiFi and VCO calibration stay with the module. Patch files are plain text ("name=value" per line).</p>
</section>
<section id="tools"><h2>For the oscillators. Patching style "Tuning": V/oct A and B to the oscillators, their sound to IN L and IN R.</h2><div class="cards" id="toolcards"></div></section>
</main>
<div id="seqdlg"><div class="wide"><div class="dlgtop"><div class="seg" id="seqTabs"></div><span style="flex:1"></span><button onclick="closeSeq()">Close</button></div>
<div id="seq">
 <div class="seqtop" id="seqTop"></div>
 <canvas id="roll2"></canvas>
 <div class="row"><button onclick="rollOct(12)">&#9650; octave</button><button onclick="rollOct(-12)">&#9660; octave</button>
  <span class="hint">Click a cell = that step plays this note, click it again = rest, drag = paint across steps. Rows follow the key and scale above.</span>
  <span style="flex:1"></span>
  <button onclick="shift(-1)">&#8592; shift</button><button onclick="shift(1)">shift &#8594;</button>
  <button onclick="transpose(-12)">-oct</button><button onclick="transpose(-1)">-1</button><button onclick="transpose(1)">+1</button><button onclick="transpose(12)">+oct</button>
  <button onclick="randomize()">random (in key)</button><button onclick="clearSeq()">all rests</button></div>
 <p class="hint" id="seqInfo"></p>
</div>
<div id="drums"><div class="seqtop" id="drTop"></div><div class="pscroll"><div class="dgrid" id="drGrid"></div></div>
 <p class="hint">Click a cell to put a hit there, drag to paint. Record: press it (here or on the module), it waits for the next downbeat, then everything you play lands on the nearest step, each drum on its own row. Under a drum's name you see what plays it: from the start GATE 1 plays drum 1, GATE 2 drum 2 and so on (change it at the sample pads in the rack). The grid shows a recording when it is finished.</p></div>
<div id="clips"></div><input type="file" id="clipFile" accept=".mid,.midi,.alc,.als" multiple style="display:none">
<div id="song">
 <h2>Song (long sequence)</h2>
 <div class="row">Sequencer plays <select id="sSrc"></select> Gate <input id="sGate2" type="number" min="5" max="100">%
  V/oct A <select id="vA2"></select> V/oct B <select id="vB2"></select></div>
 <p class="hint" id="songInfo"></p>
 <canvas id="roll" width="1060" height="220"></canvas>
 <h2>Import a MIDI file (.mid)</h2>
 <div class="row"><input type="file" id="midFile" accept=".mid,.midi" style="width:auto"></div>
 <div id="imp" style="display:none">
  <div class="row">Track <select id="iTrack"></select> Channel <select id="iCh"></select></div>
  <div class="row">Polyphony <select id="iPoly">
    <option value="high">mono: highest note</option><option value="low">mono: lowest note</option>
    <option value="last">mono: last played</option><option value="split">2 voices: highest on A, next on B</option>
    <option value="splitlow">2 voices: lowest on A, next on B</option></select>
   Grid <select id="iGrid"><option value="16">1/32</option><option value="14" selected>1/16</option><option value="15">1/16T</option>
    <option value="11">1/8</option><option value="13">1/8T</option></select>
   Start bar <input id="iStart" type="number" min="1" value="1"> Length <input id="iBars" type="number" min="1" max="128" value="64"> bars (4/4)
   Transpose <input id="iTr" type="number" value="0"> st</div>
  <div class="row">Name <input id="iName" style="width:180px"> <button class="pri" onclick="sendSong()">Send to module and play</button>
   <span class="hint" id="impInfo"></span></div>
 </div>
 <h2>Songs on the module</h2>
 <table id="slist"></table>
</div>
</div></div>
<div id="pop"></div><div id="toast"></div><div id="detail"><div class="dbox" id="dbox"></div></div>
<script>
const $=id=>document.getElementById(id);
const NN=['C','C#','D','D#','E','F','F#','G','G#','A','A#','B'],note=n=>NN[n%12]+(Math.floor(n/12)-1);
let V={},C={},P={},S={};
const opts=(list,start=0,sel)=>list.map((t,i)=>t===null?'':`<option value="${i+start}"${i+start==sel?' selected':''}>${t}</option>`).join('');
// ---------------------------------------------------------------- talking to the module
async function send(q){const r=await fetch('/api/patch?'+q,{method:'POST'});if(!r.ok){toast(await r.text());return}P=await r.json();V=P.values;keepUndo();head();}
// v3.55 Undo. SH = the values as they were after the last change. Every answer of the module is compared
// with it, so whatever changed (one value or a whole template) goes on the pile as its old values.
let SH=null,UN=[],UT=0,POSH='{}',UNB=false;
const same=(a,b)=>a===b||String(a)===String(b);
function undoPush(v,k){UN.push({v,p:POSH,k});if(UN.length>50)UN.shift();UT=Date.now();undoBtn();}
function keepUndo(){const o={};if(SH&&!UNB)for(const k in V)if(!same(V[k],SH[k])&&SH[k]!==undefined)o[k]=SH[k];if(SH&&!UNB)for(const k in SH)if(V[k]===undefined)o[k]=SH[k];SH={...V};  // the knobs of a module 9..16 that is gone are not in V
 if(!Object.keys(o).length)return;const l=UN[UN.length-1];
 if(l&&!Object.keys(l.v).length&&Date.now()-UT<3000)l.v=o;else undoPush(o);POSH=JSON.stringify(NPOS);}  // adding a module = a place and values: one step
function slideUndo(k,v){if(!SH)return;const l=UN[UN.length-1];if(l&&l.k==k&&Date.now()-UT<1500)UT=Date.now();else undoPush({[k]:SH[k]},k);SH[k]=v;}  // one move of a slider = one step
function posUndo(){const n=JSON.stringify(NPOS);if(n!=POSH){undoPush({});POSH=n;}}
function undoReset(){SH={...V};UN=[];POSH=JSON.stringify(NPOS);undoBtn();}
function undoBtn(){const b=$('undoBtn');if(b)b.disabled=!UN.length;}
async function undo(){const u=UN.pop();if(!u||UNB)return;UNB=true;
 try{NPOS=JSON.parse(u.p);POSH=u.p;posStore();const late=k=>k=='joins'?2:/^out\d+\.mode$|^mod\d+\.src$/.test(k)?0:1,e=Object.entries(u.v).sort((a,b)=>late(a[0])-late(b[0]));for(let i=0;i<e.length;i+=40)await setMany(Object.fromEntries(e.slice(i,i+40)));}finally{UNB=false;}
 $('pop').style.display='none';SEL=null;undoBtn();render();}
let TPL=[];
async function startTpl(t){const r=await fetch('/api/patch/start?t='+encodeURIComponent(t),{method:'POST'});if(!r.ok)return toast(await r.text());
 P=await r.json();V=P.values;const old=POSH;NPOS={};POSH=old;keepUndo();POSH='{}';posStore();AP={};SEL=null;head();$('pop').style.display='none';render();
 toast(t=='Empty'?'Everything is out. Undo brings it back':t+': '+(TPL.find(x=>x.name==t)||{about:''}).about);}
async function loadTpl(){try{TPL=await (await fetch('/api/templates')).json();}catch(e){TPL=[];}
 $('tplSel').innerHTML='<option value="">Start with a template&hellip;</option>'+TPL.filter(t=>t.name!='Empty').map(t=>`<option value="${t.name}" title="${t.about}">${t.name}</option>`).join('');}
addEventListener('keydown',e=>{if((e.ctrlKey||e.metaKey)&&e.key=='z'&&location.hash=='#cables'&&!/INPUT|TEXTAREA/.test(e.target.tagName)){e.preventDefault();undo();}});
const setv=(k,v)=>setMany({[k]:v});
const setMany=o=>send(Object.entries(UNB?o:joinTidy(o)).sort((a,b)=>(a[0]=='joins')-(b[0]=='joins')).map(([k,v])=>encodeURIComponent(k)+'='+encodeURIComponent(v)).join('&'));
// While a knob turns: collect the values and send them together, at most every 100 ms and never two
// requests at once. brief=1 (v3.24.4): the module only answers "ok", not the whole patch (6 KB).
let pend={},pendT=0;
function queueSet(k,v){pend[k]=v;V[k]=v;slideUndo(k,v);if(!pendT)pendT=setTimeout(flush,100);}
async function flush(){const o=pend;pend={};let e='';
 try{const r=await fetch('/api/patch?brief=1&'+Object.entries(o).map(([k,v])=>encodeURIComponent(k)+'='+encodeURIComponent(v)).join('&'),{method:'POST'});if(!r.ok)e=await r.text();}catch(x){e='no answer from the module';}
 if(e)toast(e);else if(!P.modified){P.modified=true;head();}
 pendT=Object.keys(pend).length?setTimeout(flush,100):0;}
const post=async u=>{const r=await fetch(u,{method:'POST'});if(!r.ok)toast(await r.text());return r.ok;}
function toast(t){const e=$('toast');e.textContent=t;e.style.display='block';clearTimeout(e.t);e.t=setTimeout(()=>e.style.display='none',2600);}
function head(){$('pname').innerHTML=(P.name?`<span>patch <b>${P.name}</b></span>`:'<span class="hint">unsaved patch</span>')+
 (P.modified?' <span class="bad small">changed</span>':'')+(P.name?` <button class="pri" onclick="save('${P.name}')">Save</button>`:'')+
 ` <button onclick="saveAs()">Save as&hellip;</button>`;}
function saveAs(){location.hash='#patches';setTimeout(()=>{$('newName').value=P.name||'';$('newName').focus();},50);}
// ---------------------------------------------------------------- modules: colours, ranges
// LFO = the free one of before v3.45.7: the module turns it into LFOG with trigger None, which always runs
const M={OFF:0,LFO:1,LFOG:2,ENV:3,GATE:4,VEL:5,MW:6,FIX:7,CLK:8,SEQP:9,SH:10,EUC:11,DRUM:12,LOGIC:13,NOISE:14,MPIT:15,QUANT:16,WOB:17};
const MCOL=['var(--off)','var(--lfo)','var(--lfo)','var(--env)','var(--gate)','var(--gate)','var(--gate)','var(--fix)','var(--clk)','var(--clk)','var(--lfo)','var(--clk)','var(--clk)','var(--gate)','var(--lfo)','var(--pitch)','var(--pitch)','var(--lfo)'];
// Canvas and SVG need real colours: read them from the theme's CSS variables (again after a theme switch)
const cssv=n=>getComputedStyle(document.documentElement).getPropertyValue(n).trim();
let MHEX=[],CT,CP,CM;  // cable colours: trigger, pitch, modulation
function themeCols(){MHEX=['--off','--lfo','--lfo','--env','--gate','--gate','--gate','--fix','--clk','--clk','--lfo','--clk','--clk','--gate','--lfo','--pitch','--pitch','--lfo'].map(cssv);CT=cssv('--clk');CP=cssv('--pitch');CM=cssv('--mod');}
function setTheme(t){document.documentElement.dataset.theme=t;localStorage.theme=t;themeCols();const b=$('themeBtn');if(b)b.textContent=t=='light'?'\u263E dark':'\u2600 light';if(C['out.mode'])render();}
document.documentElement.dataset.theme=localStorage.theme||'light';  // paper first; dark is one click awaythemeCols();
const N8=[0,1,2,3,4,5,6,7],M16=[...N8,...N8.map(i=>i+8)],NMOD=24;  // 8 jacks, 16 modules (v3.60), 24 cables between them
// The numbers of module i in the lists of triggers (end of rise, end of cycle, high) and of sources. Modules 9..16 came
// later, so theirs are at the end. tMod / sMod = back: which module, -1 = it isn't from one. A jack: 8 = nothing.
const tEor=i=>i<8?16+i:76+i,tEoc=i=>(i<8?24:84)+i,tHigh=i=>i<8?42+i:92+i,sOut=i=>i<8?14+i:52+i,sAll=i=>i<8?[2+i,14+i]:[52+i],tAll=i=>[tEor(i),tEoc(i),tHigh(i)];
const tMod=t=>t>=16&&t<32?t%8:t>=42&&t<50?t-42:t>=84&&t<108?8+(t-84)%8:-1,sMod=s=>s>=2&&s<10?s-2:s>=14&&s<22?s-14:s>=60&&s<68?s-52:-1;
const jMod=v=>v<8?v:v>8?v-1:-1,jVal=m=>m<0?8:m<8?m:m+1,onJ=j=>jMod(val(j,'jack'));
const BIP=[0,0,1,1,0,0,1,1,0,0,1,1,0,0,1,1],lo=i=>BIP[i]?-5:0,hi=i=>BIP[i]?5:10,mid=i=>BIP[i]?0:5;
const usesTrig=m=>(m>=2&&m<=5)||m==10||m==13||m==15||m==16;  // Logic: the trigger is input A
const K=(i,f)=>`out${i+1}.${f}`,val=(i,f)=>+V[K(i,f)];
const VTR=[8,9,72,73];  // the triggers of MIDI voices 1..4
const NOTRIG=62;  // trigger "None": nothing plugged in (TRIG_NONE in patch.h)
// A module is called after what it does, "LFO" or "LFO 2" when there are more of them (v3.25.1).
// Which of the 16 places it uses only matters inside; the jack it plays is a cable like any other.
function mName(i){const m=val(i,'mode'),same=M16.filter(j=>val(j,'mode')==m);if(!m)return (i<8?'CV ':'module ')+(i+1);return (m==M.SH?'S&H':C['out.mode'][m])+(same.length>1?' '+(same.indexOf(i)+1):'');}
const mWhere=i=>mName(i)+(val(i,'mode')&&!val(i,'jackkind')&&onJ(i)==i&&!val(i,'jackout')?` (CV ${i+1})`:'');
// The trigger sources with the modules' own names: 16.. end of rise, 24.. end of cycle, 42.. high
const trigNames=()=>C['out.gate'].map((n,t)=>{const k=tMod(t),g=k<0?0:[k,['end of rise','end of cycle','high'][tAll(k).indexOf(t)]];return g&&val(g[0],'mode')?mWhere(g[0])+' '+g[1]:t>=74&&t<78?'MIDI key '+note(+V['midi.note'+(t-73)]):t>=78&&t<80?'MIDI program '+(+V['midi.pc'+(t-77)]+1):t>=80&&t<84?'Clock '+C['out.div'][+V['clock.out'+(t-79)]]:n;});
const retrigNames=()=>['None',...trigNames().map((n,t)=>t==NOTRIG?null:n)];  // its own "None" is 0
// v3.45.6 A trigger can come from 108 places, so a list shows what this patch has now. Its last line,
// "more...", fills the list with everything, in groups. add = 1 for the retrigger lists (0 = None there).
const has=(...m)=>M16.some(i=>m.includes(val(i,'mode'))),four=()=>+V['midi.voices']==4;
const trigLive=t=>t<=12||(t==13?+V['seq2.on']:t<16?0:t<32||(t>=84&&t<100)?[M.ENV,M.LFO,M.LFOG].includes(val(tMod(t),'mode')):t>99?0:t<50?0:t<54?has(M.DRUM):t<62?+V['drum.on']:t==63||((t==72||t==73)&&four()));
const TGRP=[[8,'Gate jacks'],[11,'MIDI'],[12,'Clock'],[14,'Sequencers'],[16,'V/oct'],[32,'End of rise / cycle'],[34,'Audio in'],[42,'Buttons'],[50,'CV is high'],[62,'Drums'],[63,''],[72,'Clock'],[80,'MIDI'],[84,'Clock'],[108,'Modules']];
function groups(list,name){const g={};list.forEach(([k,h])=>{const n=name(k);g[n]=(g[n]||'')+h;});return Object.keys(g).map(n=>`<optgroup label="${n}">${g[n]}</optgroup>`).join('');}
function trigOpts(cur,add=0,all=0){const o=(v,t)=>`<option value="${v}"${v==cur?' selected':''}>${t}</option>`,l=trigNames().map((t,n)=>[n,o(n+add,t)]).filter(([n])=>n!=NOTRIG&&(all||trigLive(n)||n+add==cur));
 return (add?o(0,'None'):o(NOTRIG,'None'))+(all?groups(l,n=>TGRP.find(g=>n<g[0])[1]):l.map(x=>x[1]).join('')+`<option value="more" data-l="t${add}" data-c="${cur}">more...</option>`);}
// Capture = before the list's own onchange, which must not see "more"
document.addEventListener('change',ev=>{const e=ev.target;if(e.value!='more'||!e.selectedOptions)return;ev.stopPropagation();const d=e.selectedOptions[0].dataset;
 e.innerHTML=d.l[0]=='j'?jackOpts(+d.l[1],1):trigOpts(+d.c,+d.l[1],1);try{e.showPicker();}catch(x){}},true);  // an old browser: click once more
const modSrcName=s=>sMod(s)>=0&&val(sMod(s),'mode')?mWhere(sMod(s)):s>=48&&s<60?'CC '+V['midi.cc'+(s-47)]:C['mod.src'][s];
// ---------------------------------------------------------------- slider widget
// spec: {k: setting, min, max, log (true = log scale), step, f (number -> text), label, col, mul, on}
// mul: the shown/edited value = setting x mul (sustain is stored 0..1, shown in %)
// (the function is still called knob(): it was a knob before v3.11)
const KN={};let knN=0;
function knob(sp){const id='kn'+(knN++);KN[id]=sp;return `<div class="sld" id="${id}" style="--c:${sp.col||'var(--hi)'}"><span class="l">${sp.label}</span><div class="tr"><i class="fill"></i><b class="th"></b></div><span class="v"></span></div>`;}
const toT=(sp,v)=>sp.log?Math.log(v/sp.min)/Math.log(sp.max/sp.min):(v-sp.min)/(sp.max-sp.min);
const fromT=(sp,t)=>{t=Math.min(1,Math.max(0,t));let v=sp.log?sp.min*Math.pow(sp.max/sp.min,t):sp.min+t*(sp.max-sp.min);if(sp.step)v=Math.round(v/sp.step)*sp.step;return +v.toFixed(4);};
function drawKnob(id){const e=$(id),sp=KN[id];if(!e)return;const v=(V[sp.k]??0)*(sp.mul||1),t=Math.min(1,Math.max(0,toT(sp,v)));
 const z=sp.min<0&&!sp.log?toT(sp,0):0,f=e.querySelector('.fill');f.style.left=Math.min(z,t)*100+'%';f.style.width=Math.abs(t-z)*100+'%';
 e.querySelector('.th').style.left=t*100+'%';e.querySelector('.v').textContent=sp.f?sp.f(v):v;}
function initKnobs(root){root.querySelectorAll('.sld').forEach(e=>{const sp=KN[e.id];if(!sp||e.inited)return;e.inited=1;drawKnob(e.id);
 const tr=e.querySelector('.tr');
 const setT=t=>{const v=fromT(sp,t);queueSet(sp.k,v/(sp.mul||1));drawKnob(e.id);sp.on&&sp.on(v);};
 const atX=x=>{const r=tr.getBoundingClientRect();return (x-r.left)/r.width;};
 tr.addEventListener('pointerdown',ev=>{ev.preventDefault();tr.setPointerCapture(ev.pointerId);const x0=ev.clientX,t0=toT(sp,(V[sp.k]??0)*(sp.mul||1));
  if(!ev.shiftKey)setT(atX(ev.clientX));  // click = jump there
  const tStart=ev.shiftKey?t0:atX(ev.clientX);
  const mv=m=>{const r=tr.getBoundingClientRect();setT(tStart+(m.clientX-x0)/r.width*(m.shiftKey?0.2:1));};
  const up=()=>{tr.removeEventListener('pointermove',mv);tr.removeEventListener('pointerup',up);};
  tr.addEventListener('pointermove',mv);tr.addEventListener('pointerup',up);});
 e.addEventListener('wheel',ev=>{ev.preventDefault();setT(toT(sp,(V[sp.k]??0)*(sp.mul||1))+(ev.deltaY<0?1:-1)*(ev.shiftKey?0.004:0.02));},{passive:false});
 e.querySelector('.v').addEventListener('dblclick',()=>{const s=prompt(sp.label+' ('+(sp.unit||'')+')',((V[sp.k]??0)*(sp.mul||1)));if(s===null||isNaN(+s))return;
  const v=Math.min(sp.max,Math.max(sp.min,+s));queueSet(sp.k,v/(sp.mul||1));drawKnob(e.id);sp.on&&sp.on(v);});});}
const fHz=v=>v>=10?v.toFixed(1)+' Hz':v>=1?v.toFixed(2)+' Hz':v.toFixed(3)+' Hz',fV=v=>(v>0?'+':'')+v.toFixed(2)+' V',
 fMs=v=>v>=1000?(v/1000).toFixed(2)+' s':Math.round(v)+' ms',fPc=v=>Math.round(v)+' %';
// ---------------------------------------------------------------- shapes (the same pictures as on the screen)
const SHAPE=(s,p)=>s==0?Math.sin(2*Math.PI*p):s==1?(p<.5?4*p-1:3-4*p):s==2?2*p-1:(p<.5?1:-1);
function shapePath(s,w,h,pad){let d='';for(let x=0;x<=w;x+=2){const y=h/2-SHAPE(s,x/w)*(h/2-pad);d+=(x?'L':'M')+x+' '+y.toFixed(1);}return d;}
function envPath(i,w,h){const a=Math.sqrt(val(i,'attack_ms')/1000),d=Math.sqrt(val(i,'decay_ms')/1000),r=Math.sqrt(val(i,'release_ms')/1000),k=.72*w/(a+d+r||1);
 const xa=a*k,xd=xa+d*k,xs=xd+w*.28*.9,ys=h-2-(h-4)*val(i,'sustain');return {d:`M0 ${h-2}L${xa} 2L${xd} ${ys}L${xs} ${ys}L${w} ${h-2}`,xa,xd,xs,ys};}
function drawScope(i,pre=''){const c=$(pre+'sc'+i);if(!c)return;const r=c.getBoundingClientRect(),dpr=devicePixelRatio||1;
 if(c.width!=Math.round(r.width*dpr)){c.width=Math.round(r.width*dpr);c.height=Math.round(r.height*dpr);}
 const g=c.getContext('2d'),W=c.width,H=c.height,m=val(i,'mode'),col=MHEX[m];g.clearRect(0,0,W,H);
 const Y=v=>H-3*dpr-(v-lo(i))/(hi(i)-lo(i))*(H-6*dpr);g.strokeStyle=cssv('--grid');g.lineWidth=dpr;g.beginPath();g.moveTo(0,Y(mid(i)));g.lineTo(W,Y(mid(i)));g.stroke();
 g.strokeStyle=col;g.lineWidth=2*dpr;g.beginPath();
 if(m==M.LFO||m==M.LFOG){for(let x=0;x<=W;x+=2){const v=Math.min(hi(i),Math.max(lo(i),mid(i)+val(i,'offset')+val(i,'depth')*SHAPE(val(i,'shape'),x/W)));x?g.lineTo(x,Y(v)):g.moveTo(x,Y(v));}}
 else if(m==M.ENV){const pk=val(i,'peak')||0.01,e=envPath(i,W,H);const yy=f=>Y(f*pk);const sus=val(i,'sustain'),n=val(i,'curve')?12:1,fall=(x0,v0,x1,v1)=>{for(let k=1;k<=n;k++)g.lineTo(x0+(x1-x0)*k/n,yy(k==n?v1:v1+(v0-v1)*Math.exp(-4.6*k/n)));};g.moveTo(0,yy(0));g.lineTo(e.xa,yy(1));fall(e.xa,1,e.xd,sus);g.lineTo(e.xs,yy(sus));fall(e.xs,sus,W,0);}
 else {const v=m==M.FIX?val(i,'fixed'):(S.cv?S.cv[i]:0);g.moveTo(0,Y(v));g.lineTo(W,Y(v));}
 g.stroke();
 if(S.cv){const v=S.cv[i];g.fillStyle=cssv('--txt');g.fillRect(W-5*dpr,Y(v)-2*dpr,5*dpr,4*dpr);}}  // the live level, on the right edge
// ---------------------------------------------------------------- one module panel (rack and the pop-up use the same)
function modKnobs(i){const m=val(i,'mode'),c=MCOL[m];let h='';
 if(m==M.LFO||m==M.LFOG){h+=+V[K(i,'sync')]?`<div class="trig" style="margin:0">note length <select onchange="setv('${K(i,'div')}',this.value).then(render)">${opts(C['out.div'],0,val(i,'div'))}</select></div>`
   :knob({k:K(i,'rate'),min:0.01,max:50,log:1,f:fHz,label:'rate',unit:'Hz',col:c,on:()=>drawScope(i)});
  h+=knob({k:K(i,'depth'),min:0,max:5,step:0.01,f:v=>'±'+v.toFixed(2)+' V',label:'depth',unit:'V',col:c,on:()=>drawScope(i)});
  h+=knob({k:K(i,'offset'),min:-5,max:5,step:0.01,f:fV,label:'offset',unit:'V',col:c,on:()=>drawScope(i)});}
 if(m==M.ENV){for(const [f,l] of [['attack_ms','attack'],['decay_ms','decay']])h+=knob({k:K(i,f),min:1,max:10000,log:1,step:1,f:fMs,label:l,unit:'ms',col:c,on:()=>drawScope(i)});
  h+=knob({k:K(i,'sustain'),min:0,max:100,step:1,mul:100,f:fPc,label:'sustain',unit:'%',col:c,on:()=>drawScope(i)});
  h+=knob({k:K(i,'release_ms'),min:1,max:10000,log:1,step:1,f:fMs,label:'release',unit:'ms',col:c,on:()=>drawScope(i)});
  h+=knob({k:K(i,'peak'),min:0,max:hi(i),step:0.05,f:v=>v.toFixed(1)+' V',label:'peak',unit:'V',col:c,on:()=>drawScope(i)});}
 if(m==M.SH||m==M.NOISE){h+=knob({k:K(i,'depth'),min:0,max:5,step:0.01,f:v=>'±'+v.toFixed(2)+' V',label:'range',unit:'V',col:c,on:()=>drawScope(i)});
  h+=knob({k:K(i,'offset'),min:-5,max:5,step:0.01,f:fV,label:'offset',unit:'V',col:c,on:()=>drawScope(i)});}
 if(m==M.NOISE)h+=`<div class="trig" style="margin:0">colour <select onchange="setv('${K(i,'noise')}',this.value).then(render)">${opts(C['out.noise'],0,val(i,'noise'))}</select></div>`;
 if(m==M.WOB){h+=`<div class="trig" style="margin:0">type <select onchange="setv('${K(i,'wobble')}',this.value).then(render)">${opts(C['out.wobble'],0,val(i,'wobble'))}</select></div>`
   +knob({k:K(i,'depth'),min:.001,max:5,log:1,f:fWob,label:'depth',unit:'V',col:c,on:()=>drawScope(i)})+knob({k:K(i,'rate'),min:.01,max:50,log:1,f:fHz,label:'speed',unit:'Hz',col:c,on:()=>drawScope(i)});}
 if(m==M.QUANT)h+=`<div class="trig" style="margin:0">scale <select onchange="setv('${K(i,'qscale')}',this.value).then(render)">${qScales(i)}</select>${val(i,'qscale')?`<select title="key" onchange="setv('${K(i,'qkey')}',this.value).then(render)">${opts(KEYS,0,val(i,'qkey'))}</select>`:''}</div>`;
 if(m==M.FIX)h+=knob({k:K(i,'fixed'),min:lo(i),max:hi(i),step:0.01,f:fV,label:'voltage',unit:'V',col:c,on:()=>drawScope(i)});
 if(m==M.CLK||m==M.EUC||m==M.DRUM)h+=`<div class="trig" style="margin:0">${m==M.CLK?'every':'step ='} <select onchange="setv('${K(i,'div')}',this.value)">${opts(C['out.div'],0,val(i,'div'))}</select></div>`;
 const rs=(f,min,max,label,fmt,mul)=>knob({k:K(i,f),min,max,step:1,mul:mul||1,f:fmt||(v=>String(Math.round(v))),label,unit:'',col:c,on:()=>drawSteps(i)});
 if(m==M.EUC){h+=rs('steps',1,32,'steps');h+=rs('hits',0,32,'hits');h+=rs('rotate',0,31,'rotate');}
 if(m==M.DRUM){h+=`<div class="trig" style="margin:0">drum <select onchange="setv('${K(i,'voice')}',this.value).then(render)">${opts(C['out.voice'],0,val(i,'voice'))}</select></div>`;
  h+=rs('map',0,100,'map',fPc,100);h+=rs('fill',0,100,'fill',fPc,100);}
 if(m==M.EUC||m==M.DRUM){h+=rs('ratchet',1,4,'ratchet',v=>'x'+Math.round(v));h+=rs('chance',0,100,'chance',fPc,100);}
 if(m==M.LOGIC){const op=val(i,'op');h+=`<div class="trig" style="margin:0">type <select onchange="setv('${K(i,'op')}',this.value).then(render)">${opts(LOPS,0,op)}</select></div>`;
  if(op!=9)h+=`<div class="trig" style="margin:0">input A <select onchange="setv('${K(i,'gate')}',this.value).then(drawPatch)">${trigOpts(val(i,'gate'))}</select><i class="led" id="tl${i}" style="--c:var(--gate)"></i></div>`;
  if(op<=4)h+=`<div class="trig" style="margin:0">input B <select onchange="setv('${K(i,'inb')}',this.value).then(drawPatch)">${trigOpts(val(i,'inb'))}</select></div>`;
  if(op==7||op==8)h+=rs('chance',0,100,'chance',fPc,100);
  if(op==9){h+=`<div class="trig" style="margin:0">compare <select onchange="setv('${K(i,'inb')}',this.value)">${opts(M16.map(n=>val(n,'mode')||n<8?mName(n):null),0,val(i,'inb')%16)}</select></div>`;
   h+=knob({k:K(i,'cmp_level'),min:-5,max:10,step:0.05,f:fV,label:'above',unit:'V',col:c});}}
 return h;}
// the step row of a Euclid / Drums module (lit = hit, bright = accent), same rule as rhythm.h
function euclid(n,k,r,i){if(n<1||k<=0)return false;if(k>=n)return true;const j=(i+n-(r%n))%n;return (j*k)%n<k;}  // same as rhythm::euclid
function drawSteps(i){const el=$('st'+i);if(!el)return;const m=val(i,'mode');if(m!=M.EUC){el.innerHTML='';return;}
 const n=val(i,'steps')||1,k=val(i,'hits'),r=val(i,'rotate');let h='';for(let s=0;s<n;s++)h+=`<i class="${euclid(n,k,r,s)?'on':''}"></i>`;el.innerHTML=h;}
const fWob=v=>'±'+(v<.1?Math.round(v*1200)+' ct':v.toFixed(2)+' V');  // 1 V = 1200 cents
const MODE_HELP={7:'always the same voltage. What you patch into it is added, so an LFO can swing around 2 V, or two signals become one',2:'without a trigger it always runs. With one it only runs while that is high, and starts the wave from the beginning. Retrigger only restarts the wave',17:'the voltage patched into it comes out moving a little up and down, always a bit different. Vinyl = one slow wave per turn of the record, tape adds a fast shake. For a pitch: its out goes to V/oct, 5 to 20 cents sounds like an old record',11:'spreads HITS as evenly as possible over STEPS; ROTATE shifts the pattern',12:'one drum of a drum map: MAP moves between styles, FILL adds hits (EOR = accent)',13:'a gate made from input A and input B. Flip-flop, Chance and NOT only use A; Compare looks at the voltage of a module',10:'every trigger takes a new voltage and holds it until the next: random (offset ± range), plus the signal patched into its input. Range 0 = only that signal',15:'the note of a MIDI voice at 1 V/oct, for a third and fourth oscillator. 12-bit: steps of about 3 cents. Use CV 3, 4, 7 or 8 (&minus;5..+5 V)',14:'straight to a V/oct or CV jack it is noise you can hear, up to 10 kHz (one CV jack at a time, not together with samples on a CV jack). Blue is the brightest, then white, pink and brown. Into an S&H or another module it is a random voltage',16:'moves the voltage in its input to the nearest note of the scale (1 V/oct). Without a trigger it follows all the time; with one it takes a new note on every trigger',4:'high while its trigger is high',5:'trigger velocity as a voltage',6:'the MIDI mod wheel',9:'the sequencer note, 1 V/oct',0:'jack at 0 V'};
function modPanel(i,free){const m=val(i,'mode'),c=MCOL[m];let h=`<div class="mod" style="--c:${c}"><div class="bar"></div>
 <div class="mh"><b>${free?mName(i):`CV ${i+1}`}</b><i class="led" id="led${i}"></i><span class="rng">${free?'':BIP[i]?'−5..+5 V':'0..10 V'}</span></div>
 <div class="modes">${C['out.mode'].map((n,k)=>k==M.LFO?'':`<span class="chip${k==m?' on':''}" style="--c:${MCOL[k]}" onclick="setMode(${i},${k})">${n}</span>`).join('')}</div>
 <canvas class="scope" id="sc${i}"></canvas>`;
 if(m==M.LFO||m==M.LFOG)h+=`<div class="row" style="margin:6px 0 0"><div class="shapes">${[0,1,2,3].map(s=>`<svg viewBox="0 0 30 20" class="${s==val(i,'shape')?'on':''}" onclick="setv('${K(i,'shape')}',${s}).then(render)"><path d="${shapePath(s,30,20,4)}" stroke="${MHEX[m]}" stroke-width="2" fill="none"/></svg>`).join('')}</div>
  <span class="chip tog${+V[K(i,'sync')]?' on':''}" onclick="setv('${K(i,'sync')}',${+V[K(i,'sync')]?0:1}).then(render)">sync</span></div>`;
 if(m==M.EUC)h+=`<div class="steps" id="st${i}"></div>`;
 h+=`<div class="knobs">${modKnobs(i)}</div>`;
 if(MODE_HELP[m]!==undefined)h+=`<p class="hint small">${MODE_HELP[m]}</p>`;
 if(m==M.MPIT)h+=`<div class="trig">voice <select onchange="setv('${K(i,'gate')}',this.value).then(render)">${VTR.map((t,k)=>`<option value="${t}"${t==val(i,'gate')?' selected':''}>MIDI voice ${k+1}</option>`).join('')}</select><i class="led" id="tl${i}" style="--c:var(--gate)"></i></div>`;
 else if(usesTrig(m)&&m!=M.LOGIC)h+=`<div class="trig">trigger <select onchange="setv('${K(i,'gate')}',this.value)">${trigOpts(val(i,'gate'))}</select><i class="led" id="tl${i}" style="--c:var(--gate)"></i></div>`;
 if(m==M.ENV||m==M.LFO||m==M.LFOG)h+=`<div class="trig">retrigger <select onchange="setv('${K(i,'retrig')}',this.value).then(render)">${trigOpts(val(i,'retrig'),1)}</select>${m==M.ENV?`<span class="chip tog${val(i,'cycle')?' on':''}" onclick="setv('${K(i,'cycle')}',${val(i,'cycle')?0:1}).then(render)">cycle</span><span class="chip tog${val(i,'fromzero')?' on':''}" title="On: every new trigger closes it first and starts at 0 V. Off: it goes up from where it is" onclick="setv('${K(i,'fromzero')}',${val(i,'fromzero')?0:1}).then(render)">from 0</span><span class="chip tog${val(i,'curve')?' on':''}" title="On: decay and release die away like a string, fast first and then slower. Off: straight lines" onclick="setv('${K(i,'curve')}',${val(i,'curve')?0:1}).then(render)">natural</span>`:''}</div>`;
 if(outMask(m)>1)h+=`<div class="trig">output gives <select onchange="setv('${K(i,'output')}',this.value).then(render)">${outOpts(i)}</select></div>`;
 if(m!=M.OFF)h+=`<div class="knobs">${knob({k:K(i,'level'),min:0,max:100,step:1,mul:100,f:fPc,label:'level',unit:'%',col:c})}</div>`;
 const cs=mods().filter(x=>x.to==i);if(cs.length)h+=`<div class="cables">${cs.map(x=>`<div class="cab" onclick="cablePop(event,${x.n})">${srcName(x)} &rarr; ${C['mod.param'][x.param]} ${amtText(x)}</div>`).join('')}</div>`;
 const jm=onJ(i),jo=val(i,'jackout'),own=jm==i&&jo==0&&!val(i,'jackkind');if(free)return h+'</div>';
 h+=`<div class="jack"><span class="hole"></span>JACK ${i+1}<div class="meter"><i id="mt${i}"></i></div></div>
 <div class="trig">plays <select onchange="setJack(${i},this.value)">${jackOpts(i)}</select><select ${jm<0||val(i,'jackkind')||!jo?'hidden':''} onchange="setv('${K(i,'jackout')}',this.value).then(render)">${opts(C['out.jackout'],0,jo)}</select></div>
 ${own?'':`<p class="hint small">${jm<0&&!val(i,'jackkind')?'Nothing is plugged into this jack (0 V).':`This jack plays ${jackText(i)}.`}</p>`}</div>`;return h;}
// v3.38: a module has one output. outMask = which signals it can give (bit 0 main, 1 inverted, 2 end of
// rise, 3 end of cycle), the same as outputChoices() in patch.h
const outMask=m=>[M.LFO,M.LFOG,M.ENV,M.DRUM].includes(m)?15:[M.GATE,M.VEL,M.MW,M.CLK,M.SH,M.EUC].includes(m)?3:1;
const OUTL=['out','inverted','end of rise','end of cycle'],outOpts=i=>opts(OUTL.map((l,k)=>outMask(val(i,'mode'))>>k&1?l:null),0,val(i,'output'));
const qScales=i=>opts(['scale of the patch',...Object.keys(SCALES)],0,val(i,'qscale'));
// What CV jack j plays. jackkind 0 = a module; 1 = a gate or trigger, 2 = a voltage source and
// 3 = a copy of a V/oct jack go straight to it and need no module
const plugJack=(j,m,jo=0)=>({[K(j,'jack')]:jVal(m),[K(j,'jackout')]:jo,[K(j,'jackkind')]:0});
const onJack=(j,k,x)=>val(j,'jackkind')==k&&val(j,'jacksrc')==x;
function jackText(j){const k=val(j,'jackkind'),x=val(j,'jacksrc'),m=onJ(j),jo=val(j,'jackout');
 return k==1?trigNames()[x]:k==2?modSrcName(x):k==3?'the same as V/oct '+'AB'[x&1]:k==4?'samples':m<0?'nothing':mName(m)+(jo?' '+C['out.jackout'][jo].toLowerCase():'');}
const srcLive=s=>(s>=10&&s<=13)||s==40||(s==41&&+V['seq2.on'])||s==42||s==43||(s>=44&&s<=47&&four());
const SGRP=s=>s<14||(s>=42&&s<48)?'MIDI':s<24?'Audio in':s<32?'Buttons':s<40?'Gate jacks':s<42?'Sequencers':s<60?'MIDI CC':'Modules';
function jackOpts(j,all=0){const k=val(j,'jackkind'),x=k?val(j,'jacksrc'):val(j,'jack'),me=(kk,v)=>kk==k&&(v==x||k==4),o=(kk,v,t)=>`<option value="${kk}:${v}"${me(kk,v)?' selected':''}>${t}</option>`,
  mod=M16.filter(m=>val(m,'mode')||(!k&&jVal(m)==x)||(all&&m==j)).map(m=>o(0,jVal(m),val(m,'mode')?mName(m):'module '+(m+1)+' (off)')).join('');
 // Straight to a jack: MIDI gates, sequencers and the clock. The gate jacks and what a module makes are under "more..."
 const src=C['mod.src'].map((_,s)=>[s,o(2,s,modSrcName(s))]).filter(([s])=>s>=10&&(s<14||s>21)&&s<60&&(all||srcLive(s)||me(2,s))),
  tr=trigNames().map((t,n)=>[n,o(1,n,t)]).filter(([n])=>n!=NOTRIG&&(all||(trigLive(n)&&n>7&&(n<16||(n>31&&n<84)))||me(1,n)));
 return o(0,8,'nothing')+(mod?`<optgroup label="Modules">${mod}</optgroup>`:'')+(all||smpAny()||k==4?o(4,0,'samples'):'')+`<optgroup label="Copy of">${o(3,0,'V/oct A')+o(3,1,'V/oct B')}</optgroup>`
  +(all?groups(src,n=>SGRP(n)+' (voltage)')+groups(tr,n=>TGRP.find(g=>n<g[0])[1]+' (gate)'):`<optgroup label="Voltages">${src.map(x=>x[1]).join('')}</optgroup><optgroup label="Gates">${tr.map(x=>x[1]).join('')}</optgroup><option value="more" data-l="j${j}">more...</option>`);}
const smpAny=()=>N8.some(p=>V[`pad${p+1}.file`]);
async function setJack(j,v){const [k,x]=v.split(':').map(Number);await setMany(k==4?smpTo(j):k?{[K(j,'jackkind')]:k,[K(j,'jacksrc')]:x}:plugJack(j,jMod(x)));render();}
// Empties the jacks that play one of these triggers or sources (their block goes away)
function jackClear(o,trigs,srcs){N8.forEach(j=>{const k=val(j,'jackkind'),x=val(j,'jacksrc');if((k==1&&trigs.includes(x))||(k==2&&srcs.includes(x)))Object.assign(o,plugJack(j,-1));});}
// On the rack a module belongs to its CV jack: turning it on also plugs it in again
const newWob=i=>({[K(i,'depth')]:.0125,[K(i,'rate')]:.56,[K(i,'offset')]:0});  // 15 cents, 33 turns a minute
function setMode(i,m){const o={[K(i,'mode')]:m};if(m==M.WOB&&val(i,'mode')!=m)Object.assign(o,newWob(i));if(m&&!val(i,'mode')){if(val(i,'jackkind')||onJ(i)<0)Object.assign(o,plugJack(i,i));if(val(i,'gate')==NOTRIG)o[K(i,'gate')]=i;}if(m==M.MPIT&&!VTR.includes(val(i,'gate')))o[K(i,'gate')]=8;if(m==M.QUANT||(m==M.LFOG&&val(i,'mode')!=m))o[K(i,'gate')]=NOTRIG;else if(m!=val(i,'mode')&&val(i,'mode')==M.LFOG&&m!=M.MPIT&&val(i,'gate')==NOTRIG)o[K(i,'gate')]=i;setMany(o).then(render);}
function midiPanel(){return `<div class="mod" style="--c:var(--gate)"><div class="bar"></div><div class="mh"><b>MIDI IN</b><i class="led" id="ledMidi"></i></div>
 <div class="trig">channel <select onchange="setv('midi.channel',this.value)"><option value="0">all</option>${opts(Array.from({length:16},(_,i)=>i+1),1,+V['midi.channel'])}</select></div>
 <div class="trig" title="Lowest + highest: MIDI 1 plays the lowest key you hold, MIDI 2 the highest. One key plays on both.">voices <select onchange="setv('midi.voices',this.value)">${opts(['1 (mono)','2: lowest + highest key','2: keys in turn','4 voices'],1,+V['midi.voices'])}</select></div>
 <div class="trig" title="With SW3 at -5..+5 V the two V/oct jacks have their own 0 V note, next to SW3. This one is then only for a sequencer pitch on a CV jack">0 V note${S.bipolar?' (CV)':''} <select onchange="setv('midi.zeronote',this.value)">${Array.from({length:128},(_,n)=>`<option value="${n}"${n==+V['midi.zeronote']?' selected':''}>${note(n)}</option>`).join('')}</select></div>
 <div class="trig">drift corr. <select onchange="setv('midi.driftcorr',this.value)">${opts(['off','on'],0,+V['midi.driftcorr'])}</select></div>
 <div class="knobs">${knob({k:'midi.bend',min:0,max:24,step:1,f:v=>v+' st',label:'bend',col:'var(--gate)'})}${knob({k:'midi.glide',min:0,max:1000,step:5,f:v=>v?Math.round(v)+' ms':'off',label:'glide',col:'var(--gate)'})}</div>
 <div class="trig" title="Tied = you press the next key before you let go of the last one">glide between <select onchange="setv('midi.glide_always',this.value)">${opts(['tied notes','all notes'],0,+V['midi.glide_always'])}</select></div>
 <p class="hint small" id="midiInfo">waiting for MIDI&hellip;</p></div>`;}
function clockPanel(){return `<div class="mod" style="--c:var(--clk)"><div class="bar"></div><div class="mh"><b>CLOCK</b><i class="led" id="ledClk" style="--c:var(--clk)"></i></div>
 <div class="modes">${C['clock.source'].map((n,k)=>`<span class="chip${k==+V['clock.source']?' on':''}" onclick="setv('clock.source',${k}).then(render)">${n}</span>`).join('')}</div>
 <div class="knobs">${knob({k:'clock.bpm',min:20,max:300,step:0.5,f:v=>v.toFixed(1),label:'bpm',col:'var(--clk)'})}${knob({k:'clock.beats',min:1,max:16,step:1,f:v=>String(Math.round(v)),label:'beats per bar',col:'var(--clk)'})}</div>
 ${[['gatein.clock','clock in'],['gatein.reset','reset in'],['gatein.run','run in']].map(([k,l])=>`<div class="trig">${l} <select onchange="setv('${k}',this.value).then(render)">${opts(C[k],0,+V[k])}</select></div>`).join('')}
 ${+V['gatein.clock']?`<div class="trig">one pulse = <select onchange="setv('gatein.div',this.value)">${opts(C['gatein.div'],0,+V['gatein.div'])}</select></div>`:''}
 <p class="hint small" id="clkInfo"></p></div>`;}
// ---- the hardware: gate inputs, mute buttons, V/oct jacks, audio inputs (ADC)
// Everything that listens to trigger source t (gate jack, button, sequencer ...)
function trigUsers(t){const u=[];for(const i of M16){const m=val(i,'mode');if(!m)continue;if((usesTrig(m)&&val(i,'gate')==t)||val(i,'retrig')==t+1||(m==M.LOGIC&&val(i,'op')<=4&&val(i,'inb')==t))u.push(i<8?'CV '+(i+1):mName(i));}
 N8.forEach(j=>{if(onJack(j,1,t))u.push(`CV ${j+1} jack`);});joinList().forEach(j=>{if(j.src==t)u.push(jName(j.to));});return u;}
// v3.26: the trigger inputs that are one setting each: {id: port, k: setting, b: block, l: label}
const TIN=[...[1,2].flatMap(n=>[['run','run'],['dir_in','reverse'],['reset','reset'],['next','next bank'],['prev','previous bank']].map(([k,l])=>({id:'s'+n+k,k:(n==2?'seq2.':'seq.')+k,b:'s'+n,l}))),
 {id:'qnext',k:'drum.next',b:'q0',l:'next pattern'},{id:'qprev',k:'drum.prev',b:'q0',l:'previous pattern'},...[1,2,3,4,5,6,7,8].map(n=>({id:'qm'+n,k:'drum.mute'+n,b:'q0',l:'mute '+n}))];
const TBLK={s1:'sequencer 1',s2:'sequencer 2',q0:'drum sequencer'},tinName=t=>TBLK[t.b]+': '+t.l;
const tinUsers=x=>TIN.filter(t=>+V[t.k]==x).map(tinName),tinUsed=b=>TIN.some(t=>t.b==b&&+V[t.k]!=NOTRIG);
const tinSel=(k,l,after='render')=>`<div class="trig">${l} <select onchange="setv('${k}',this.value).then(${after})">${trigOpts(+V[k])}</select></div>`;
// Which sequencer a V/oct jack plays (0 = none). 3 = "the jack's own" (A = 1, B = 2), 5 / 6 = sequencer 1 / 2
const vSeq=o=>{const f=+V[o?'voct.b':'voct.a'];return f==3?o+1:f==5?1:f==6?2:0;},seqV=(n,o)=>n==o+1?3:4+n;
const seqJacks=n=>[0,1].filter(o=>vSeq(o)==n).map(o=>'V/oct '+'AB'[o]);
const modUsers=src=>mods().filter(x=>x.src==src).map(x=>(x.to<8?'CV '+(x.to+1):mName(x.to))+' '+C['mod.param'][x.param].toLowerCase()).concat(N8.filter(j=>onJack(j,2,src)).map(j=>`CV ${j+1} jack`));
const FN_SHORT=f=>((C['btn.func']||[])[f]||'').replace(/ \((while held|held|on \/ off)\)/,'').replace(' its CV','');
// The function of a button (g = 'btn') or a gate input (g = 'gate'): both have the same list
function fnSelect(g,i){const k=g+(i+1),f=+V[k+'.func'];
 return `<select title="what it does" onchange="setFn('${k}.func',this.value)">${opts(C['btn.func'],0,f)}</select>
  ${isTr(f)?`<select title="interval" onchange="setFn('${k}.semis',this.value)">${Array.from({length:49},(_,n)=>24-n).map(n=>`<option value="${n}"${n==+V[k+'.semis']?' selected':''}>${ivName(n)}</option>`).join('')}</select>`:''}`;}
async function setFn(k,v){await setv(k,v);render();const m=$('pop').dataset.ctl;if(m&&$('pop').style.display=='block')ctlFill(m);}
const padUsers=t=>N8.filter(i=>V[`pad${i+1}.file`]&&+V[`pad${i+1}.trig`]==t).map(i=>V[`pad${i+1}.file`]);
function gateUse(g){const use=[...trigUsers(g),...padUsers(g),...tinUsers(g),...modUsers(32+g)];[['gatein.clock','clock'],['gatein.reset','reset'],['gatein.run','run']].forEach(([k,l])=>{if(+V[k]==g+1)use.push(l);});return use;}
function gateCell(g){const use=gateUse(g);
 return `<div class="cell"><div class="top"><span class="hole"></span>GATE ${g+1}<i class="led" id="gi${g}" style="--c:var(--gate);margin-left:auto"></i></div>${fnSelect('gate',g)}<div style="margin-top:6px;min-height:28px">${use.length?'&rarr; '+use.join(', '):'triggers nothing'}</div></div>`;}
// v3.20: the 8 buttons, each with its own function. The usual one (v3.23) shows its CV on
// the module's screen. Mute buttons light when their CV is muted, the others when they are on. Any button is also a trigger ("Button n") and a cable
// source, so a Gate / Latch button can start envelopes or turn knobs (a macro).
const IVN=['','minor 2nd','major 2nd','minor 3rd','major 3rd','4th','tritone','5th','minor 6th','major 6th','minor 7th','major 7th','octave'];
const ivName=n=>(n>0?'+':'')+n+' st'+(n?' '+(Math.abs(n)==24?'2 octaves':Math.abs(n)>12?'octave + '+IVN[Math.abs(n)-12]:IVN[Math.abs(n)]):' (no change)');
const isTr=f=>f==6||f==9;  // the two Transpose functions
function btnCell(b){const f=+V['btn'+(b+1)+'.func'],use=[...trigUsers(34+b),...padUsers(34+b),...tinUsers(34+b),...modUsers(24+b)];
 return `<div class="cell"><div class="top"><span class="pbtn" id="mb${b}" ${f?'':`style="cursor:pointer" title="click = mute CV ${b+1}" onclick="post('/api/mute?i=${b+1}').then(tick)"`}>${b+1}</span><span style="font-weight:400;font-size:11px">${use.length?'&rarr; '+use.join(', '):''}</span></div>
  ${fnSelect('btn',b)}</div>`;}
const VO=['Hold','MIDI 1','MIDI 2','Seq','Samples','Seq 1','Seq 2','MIDI 3','MIDI 4'];
// Which jack V/oct A (0) and B (1) really use: 0 = the left one (J22), 1 = the right one (J23). It
// depends on the pairing setting. v3.35.2: this page always drew B on the left, but with the
// default pairing (IN L with the left jack) A comes out there.
let STRAIGHT=false;  // true = the other pairing, L>J23 R>J22
const voctCol=o=>STRAIGHT?1-o:o;
function voctPanel(o){const k=o?'voct.b':'voct.a',f=+V[k],c='var(--pitch)';
 return `<div class="mod" style="--c:${c}"><div class="bar"></div><div class="mh"><b>V/OCT ${o?'B':'A'}</b><span class="rng">${voctCol(o)?'right':'left'} jack (${voctCol(o)?'J23':'J22'})</span></div>
 <div class="seg" style="margin-top:10px">${[[0],[1],[2],...(+V['midi.voices']>3||f>6?[[7],[8]]:[]),[seqV(1,o),'Seq 1'],[seqV(2,o),'Seq 2'],[4],...M16.filter(i=>[M.QUANT,M.WOB,M.FIX,M.SEQP,M.MPIT].includes(val(i,'mode'))||f==9+i).map(i=>[9+i,mName(i)])].map(([i,l])=>`<span class="${i==f||(i<9&&l&&vSeq(o)==+l[4])?'on':''}" onclick="setv('${k}',${i}).then(render)">${l||VO[i]}</span>`).join('')}</div>
 <div style="font-size:22px;margin:12px 0 2px" id="vv${o}">&ndash;</div><div class="hint" id="vn${o}"></div>
 <p class="hint small">${['Pitch hold: the tuner keeps the VCO on its note (Menu &gt; Tuning &gt; Pitch hold).','MIDI voice 1, 1 V/oct.','MIDI voice 2, 1 V/oct.','The pitch of a sequencer, 1 V/oct.','Drum samples from the SD card, set up under Samples below. This jack goes to a mixer, not to a VCO. Set SW3 to &minus;5..+5 V.','','','MIDI voice 3, 1 V/oct.','MIDI voice 4, 1 V/oct.'][vSeq(o)?3:f]||(f>8?'The output of '+mName(f-9)+'.':'')}</p></div>`;}
// ---- drum samples (v3.23): 8 pads, each plays a file from the SD card when its trigger comes
let SMP=null,smpT=0,smpBusy=false;  // SMP = the last answer of /api/samples
// v3.39: samples play on three places: 0 = V/oct A, 1 = V/oct B, 2 = one CV jack (jackkind 4). The out
// of a pad says which of them it uses: outM = as bits, outI = back to the number of the setting.
const OUTM=[1,2,3,0,4,5,6,7],outM=o=>OUTM[+o]||0,outI=m=>OUTM.indexOf(m);
const smpCv=()=>N8.findIndex(j=>val(j,'jackkind')==4),dOn=d=>d==2?smpCv()>=0:+V[d?'voct.b':'voct.a']==4;
const dName=d=>d==2?'CV '+(smpCv()+1):'V/oct '+'AB'[d];
const smpTo=j=>{const o={};N8.forEach(k=>{if(k!=j&&val(k,'jackkind')==4)Object.assign(o,plugJack(k,-1));});o[K(j,'jackkind')]=4;return o;};
const inDist=i=>+V['dist.on']&&!!(+V['dist.pads']>>i&1),distOn=d=>+V['dist.on']&&dOn(d)&&!!(outM(V['dist.out'])>>d&1);
// The setting `key` (the out of a pad or of the distortion) plays on place d too
const outTo=(key,d)=>{let m=1<<d;[0,1,2].forEach(e=>{if(dOn(e)&&outM(V[key])>>e&1)m|=1<<e;});return {[key]:outI(m)};};
const smpJack=()=>[0,1,2].some(dOn);
const smpUsed=()=>smpJack()||N8.some(i=>V[`pad${i+1}.file`]);
async function loadSmp(){smpBusy=true;try{const r=await fetch('/api/samples');if(r.ok)SMP=await r.json();}catch(e){}smpBusy=false;drawSmp();}
function smpLater(){clearTimeout(smpT);smpT=setTimeout(loadSmp,700);}  // the module needs a moment to read a file
const esc=t=>String(t).replace(/&/g,'&amp;').replace(/</g,'&lt;').replace(/"/g,'&quot;');
// What a pad does to its sample (v3.27): length, envelope and distortion
const fxKnobs=i=>{const k='pad'+(i+1)+'.',c='var(--pitch)';return knob({k:k+'stretch',min:.25,max:4,log:1,mul:1,f:v=>Math.round(v*100)+' %',label:'length',col:c})
 +knob({k:k+'attack',min:0,max:500,step:1,f:fMs,label:'attack',col:c})+knob({k:k+'decay',min:5,max:4000,log:1,step:1,f:v=>v>=3990?'whole':fMs(v),label:'decay',col:c})
 +knob({k:k+'drive',min:0,max:1,step:.01,f:v=>(v*100).toFixed(0)+' %',label:'drive',col:c});};
const keepSel=(i,after)=>`<div class="trig">pitch changes <select onchange="setv('pad${i+1}.keep',this.value)${after||''}">${opts(['the length too (tape)','only the pitch'],0,+V[`pad${i+1}.keep`])}</select></div>`;
let FXO={};  // which pads show these in the rack
function padCell(i){const k='pad'+(i+1)+'.',f=V[k+'file']||'',st=f&&SMP&&SMP.pads?SMP.pads[i]:'',names=SMP?SMP.files.map(x=>x.name):[];
 if(f&&!names.includes(f))names.unshift(f);
 return `<div class="cell"><div class="top"><button title="play it" onclick="playPad(${i})"${f?'':' disabled'} style="padding:2px 8px">&#9654;</button>PAD ${i+1}<i class="led" id="pd${i}" style="--c:var(--pitch);margin-left:auto"></i></div>
  <select title="sample" onchange="setPad(${i},this.value)"><option value="">(empty)</option>${names.map(n=>`<option${n==f?' selected':''}>${esc(n)}</option>`).join('')}</select>
  ${f?`<select title="trigger" onchange="setv('${k}trig',this.value).then(render)">${opts(C['pad.trig'],0,+V[k+'trig'])}</select>
  <select title="which jack" onchange="padOut(${i},+this.value)">${opts(C['pad.out'],0,+V[k+'out'])}</select>
  ${knob({k:k+'level',min:0,max:1,step:.01,mul:1,f:v=>(v*100).toFixed(0)+' %',label:'level',col:'var(--pitch)'})}
  ${knob({k:k+'semis',min:-24,max:24,step:1,f:v=>(v>0?'+':'')+v+' st',label:'tune',col:'var(--pitch)'})}
  <details${FXO[i]?' open':''} ontoggle="FXO[${i}]=this.open"><summary class="hint small">length, envelope, drive</summary>${fxKnobs(i)}${keepSel(i)}</details>`:''}
  ${st&&st!='ok'?`<div style="color:var(--bad);margin-top:6px">${st}</div>`:''}</div>`;}
function drawSmp(){const e=$('rSmp');if(!e||$('rack').style.display=='none')return;
 if(!smpUsed()&&!SMP){e.innerHTML='<div class="row" style="margin-top:16px"><button onclick="loadSmp()">Drum samples</button><span class="hint">play WAV files from the SD card on a V/oct jack</span></div>';return;}
 if(!SMP&&!smpBusy)loadSmp();
 const n=SMP?SMP.files.length:0;
 e.innerHTML=`<div class="lbl">SAMPLES &mdash; 8 pads, played on ${[0,1,2].filter(dOn).map(dName).join(' and ')||'(no jack yet: choose a sample)'}</div>
 <div class="pscroll"><div class="r8">${N8.map(padCell).join('')}</div></div>
 <div class="row" style="margin-top:8px"><button onclick="$('smpF').click()">Add sound files</button><input type="file" id="smpF" accept="audio/*" multiple style="display:none" onchange="upFiles(this.files)">
  <button onclick="starterKit()">Make a starter kit</button>
  <button class="pri" onclick="openSeq(4)">Drum sequencer</button><button onclick="distPop(event)">Distortion${+V['dist.on']?': '+C['dist.type'][+V['dist.type']].toLowerCase():''}</button>
  ${n?`<select id="smpDel"><option value="">delete a file&hellip;</option>${SMP.files.map(x=>`<option>${esc(x.name)}</option>`).join('')}</select><button class="bad" onclick="delSmp($('smpDel').value)">Delete</button>`:''}
  <span class="hint" id="smpInfo">${SMP?(SMP.sd?`${n} file${n==1?'':'s'} on the card, ${SMP.free_kb} KB memory free`:'<span style="color:var(--bad)">no SD card in the module</span>'):'reading the card&hellip;'}</span></div>
 <p class="hint small">Any sound file your browser can play works: it is made mono, 20 kHz and at most 4 seconds long before it goes to the card. A starter kit is 8 drum sounds made by this page.</p>`;
 initKnobs(e);}
// Choosing a sample also gives its jack to the samples, otherwise nothing would sound. Without a CV
// jack for samples yet: an empty one, -5..+5 V first
function jackFor(out){const m=outM(out),o={};if(m&1)o['voct.a']=4;if(m&2)o['voct.b']=4;
 if(m&4&&!dOn(2)){const j=[7,6,3,2,5,4,1,0].find(j=>!val(j,'jackkind')&&(onJ(j)<0||!val(onJ(j),'mode')))??7;Object.assign(o,smpTo(j));}return o;}
async function setPad(i,f){const k='pad'+(i+1)+'.',o={[k+'file']:f},j=f?jackFor(+V[inDist(i)?'dist.out':k+'out']):{},n=Object.keys(j).filter(x=>j[x]==4&&+V[x]!=4);
 await setMany(Object.assign(o,j));if(n.length)toast(`${n.map(x=>x=='voct.a'?'V/oct A':x=='voct.b'?'V/oct B':'CV '+x[3]).join(' and ')} now plays samples: patch it to a mixer`);render();smpLater();}
async function padOut(i,out){await setMany(Object.assign({[`pad${i+1}.out`]:out},jackFor(out)));render();}
async function playPad(i){const k=inDist(i)?'dist.out':`pad${i+1}.out`;if(+V[k]==3)return toast((inDist(i)?'The distortion':'Its out')+' goes nowhere yet: drag its out to a V/oct or CV jack');if(!smpJack())await setMany(jackFor(+V[k]));await post('/api/samples/play?pad='+(i+1));}
async function delSmp(n){if(!n||!confirm('Delete sample '+n+' from the card?'))return;await post('/api/samples/delete?name='+encodeURIComponent(n));loadSmp();}
const RATE=20000;
function wavBlob(x){const b=new ArrayBuffer(44+x.length*2),d=new DataView(b),w=(o,t)=>[...t].forEach((c,i)=>d.setUint8(o+i,c.charCodeAt(0)));
 w(0,'RIFF');d.setUint32(4,36+x.length*2,true);w(8,'WAVEfmt ');d.setUint32(16,16,true);d.setUint16(20,1,true);d.setUint16(22,1,true);d.setUint32(24,RATE,true);d.setUint32(28,RATE*2,true);d.setUint16(32,2,true);d.setUint16(34,16,true);
 w(36,'data');d.setUint32(40,x.length*2,true);x.forEach((v,i)=>d.setInt16(44+i*2,Math.max(-1,Math.min(1,v))*32767,true));return new Blob([b],{type:'audio/wav'});}
async function upOne(name,x){const f=new FormData();f.append('file',wavBlob(x),'s.wav');
 const r=await fetch('/api/samples/upload?name='+encodeURIComponent(name),{method:'POST',body:f});if(!r.ok)throw Error(await r.text());return r.text();}
async function upFiles(l){let n=0;const bad=[];
 for(const f of l){const name=f.name.replace(/\.[^.]*$/,'').replace(/[^A-Za-z0-9 _-]/g,'').trim().slice(0,23).trim()||'Sample';$('smpInfo').textContent=`sending ${name} (${++n} of ${l.length})`;
  try{const a=await new OfflineAudioContext(1,1,RATE).decodeAudioData(await f.arrayBuffer()),len=Math.min(4*RATE,Math.max(1,a.length)),c=new OfflineAudioContext(1,len,RATE),s=c.createBufferSource();  // decoding also brings it to 20 kHz
   s.buffer=a;s.connect(c.destination);s.start();const x=(await c.startRendering()).getChannelData(0);
   if(a.length>len)for(let i=0;i<200;i++)x[len-1-i]*=i/200;  // cut off at 4 s: fade the end
   await upOne(name,x);}catch(e){bad.push(f.name+': '+(e.name=='EncodingError'?'not a sound file':e.message));}}
 await loadSmp();toast(bad.length?bad.join('; '):`${n} sample${n==1?'':'s'} on the card`);}
// The starter kit: every sound is a formula of the time t in seconds
function kit(){const S=Math.sin,X=Math.exp,P=2*Math.PI,N=()=>Math.random()*2-1;let q=0;const hiss=()=>{const n=N(),y=(n-q)*.6;q=n;return y;};  // noise with the lows taken out
 const drop=(f,d,r)=>t=>S(P*(f*t+d/r*(1-X(-r*t))));  // a sine that falls from f+d Hz to f Hz
 const k=drop(48,170,32),tm=drop(105,70,14),sq=(f,t)=>(f*t%1<.5?1:-1);
 return {'Kick':[.5,t=>k(t)*X(-7*t)*.95],'Snare':[.3,t=>S(P*185*t)*X(-22*t)*.5+hiss()*X(-15*t)*.8],'Hat closed':[.09,t=>hiss()*X(-55*t)*.8],'Hat open':[.45,t=>hiss()*X(-9*t)*.7],
  'Clap':[.3,t=>hiss()*(t<.03?X(-160*(t%.01)):X(-18*(t-.03)))*.9],'Tom':[.5,t=>tm(t)*X(-8*t)*.9],'Rim':[.06,t=>(S(P*1700*t)*.6+S(P*480*t)*.4)*X(-80*t)],'Cowbell':[.35,t=>(sq(540,t)+sq(800,t))*.3*X(-11*t)]};}
async function starterKit(){if(!SMP||!SMP.sd)return toast('There is no SD card in the module');
 const have=SMP.files.map(f=>f.name.toLowerCase());let n=0;
 try{for(const [name,[dur,fn]] of Object.entries(kit())){if(have.includes(name.toLowerCase()))continue;  // never write over a file of yours
  $('smpInfo').textContent='making '+name;const len=Math.round(dur*RATE),x=Float32Array.from({length:len},(_,i)=>fn(i/RATE)*Math.min(1,(len-1-i)/100));await upOne(name,x);n++;}
 }catch(e){toast(e.message);}
 await loadSmp();if(n)toast(`${n} drum sounds added. Put them on the pads below.`);}
function adcPanel(ch){return `<div class="mod" style="--c:var(--fix)"><div class="bar"></div><div class="mh"><b>AUDIO IN ${ch?'R':'L'}</b><i class="led" id="al${ch}"></i><span class="rng">${ch?'J28':'J26'}</span></div>
 <div style="font-size:22px;margin:12px 0 2px" id="af${ch}">&ndash;</div><div class="hint" id="an${ch}"></div>
 <div class="jack"><span>level</span><div class="meter"><i id="am${ch}" style="--c:var(--fix);left:0"></i></div></div>
 <div class="knobs">${knob({k:'audio.threshold',min:0.05,max:10,step:0.05,f:v=>v.toFixed(2)+' Vpp',label:'gate level',unit:'Vpp',col:'var(--fix)'})}</div>
 <p class="hint small">Measures the VCO that its paired V/oct jack plays (pairing: Menu &gt; Tuning &gt; Pitch hold). It is also a source: "Audio in ${ch?'R':'L'}" triggers a module while the input is louder than the gate level, and "Audio ${ch?'R':'L'} level" follows its loudness on a patch cable. AC-coupled: audio only, no slow CV.</p></div>`;}
// One narrow card per CV jack; the chosen one (SELM) has all its settings in the panel below the row
let SELM=+(localStorage.selm||0),ADV=localStorage.adv=='1';
function cvCard(i){const m=val(i,'mode'),jm=onJ(i),jo=val(i,'jackout');
 return `<div class="cell cvc${i==SELM?' sel':''}" style="--c:${MCOL[m]}" onclick="pick(${i})"><div class="top">CV ${i+1}<i class="led" id="cled${i}" style="margin-left:auto"></i></div>
  <select onclick="event.stopPropagation()" onchange="SELM=${i};setMode(${i},+this.value)">${opts(C['out.mode'].map((n,k)=>k==M.LFO?null:n),0,m)}</select>
  <canvas class="scope" id="csc${i}"></canvas><div class="sum">${modSummary(i)}${usesTrig(m)&&!((m==M.QUANT||m==M.LFOG)&&val(i,'gate')==NOTRIG)?`<br>on ${trigNames()[val(i,'gate')]}`:''}</div>
  <div class="jack" style="margin-top:8px"><span class="hole"></span><div class="meter"><i id="cmt${i}"></i></div></div>
  <div style="margin-top:4px">${BIP[i]?'&minus;5..+5 V':'0..10 V'}${val(i,'jackkind')?' &middot; plays '+jackText(i):jm==i&&!jo?'':jm<0?' &middot; '+(m?'internal, not on this jack':'nothing plugged in'):` &middot; plays ${mName(jm)}${jo?' '+C['out.jackout'][jo].toLowerCase():''}`}</div></div>`;}
function pick(i){SELM=i;localStorage.selm=i;drawRack();}
function seqPanel(n){const p=n==2?'seq2.':'seq.',on=n==1||+V['seq2.on'],u=[...trigUsers(11+n),...tinUsers(11+n)],B=playBank(n),ns=allNotes(n,B),k=+V[bKey(n,B,'steps')],vo=seqJacks(n),run=+V[p+'run']!=NOTRIG;
 return `<div class="mod" style="--c:var(--clk)"><div class="bar"></div><div class="mh"><b>SEQUENCER ${n}</b><span class="rng">${on?(n==1&&+V['seq.source']?'plays the song':'bank '+B+', '+k+' x '+C['seq.div'][+V[p+'div']]):'off'}</span></div>
 <div class="steps" style="margin-top:12px;cursor:pointer" onclick="openSeq(${n})">${Array.from({length:k},(_,s)=>`<i class="${ns[s]?'on':''}" style="height:22px"></i>`).join('')}</div>
 <p class="hint small">Triggers: ${u.length?u.join(', '):'nothing yet'}. Pitch: ${vo.join(', ')||'no V/oct jack'}.</p>
 ${tinSel(p+'run','run while high')}${run?`<div class="trig">on start <select onchange="setv('${p}start',this.value).then(render)">${opts(C['seq.start'],0,+V[p+'start'])}</select></div>`:''}${tinSel(p+'dir_in','reverse while high')}${tinSel(p+'reset','reset to step 1')}${tinSel(p+'next','next bank')}${tinSel(p+'prev','previous bank')}
 <div class="row"><button class="pri" onclick="openSeq(${n})">Edit steps</button>${n==2?`<button onclick="setv('seq2.on',${on?0:1}).then(render)">Turn ${on?'off':'on'}</button>`:`<button onclick="openSeq(3)">Song / MIDI file</button>`}</div></div>`;}
function setAdv(on){ADV=on;localStorage.adv=on?'1':'0';drawRack();}
// SW3 = the panel switch for the range of both V/oct outputs. No wire tells the ESP where it is.
async function setSw3(b){if(await post('/api/set?bipolar='+b)){S.bipolar=!!b;drawSw3();toast('V/oct range set to '+(b?'-5..+5 V':'0..10 V'));}}
async function setZero(o,v){if(await post('/api/set?ch='+o+'&zeronote='+v)){toast('Tune oscillator '+'AB'[o]+' to '+note(+v)+' at 0 V');setTimeout(poll,300);}}
async function setLin(o,v){if(await post('/api/set?ch='+o+'&lin='+v))toast('Note correction '+'AB'[o]+(+v?' on':' off'));}
function drawZero(){if(!S.voct_zero)return;$('zrow').style.display=S.bipolar?'':'none';
 for(const o of [0,1]){const z=$('zn'+o),l=$('ln'+o),st=(S.voct_lin||[0,0])[o];
  if(document.activeElement!=z)z.innerHTML=Array.from({length:49},(_,i)=>i+24).map(n=>`<option value="${n}"${n==S.voct_zero[o]?' selected':''}>${note(n)}</option>`).join('');
  if(document.activeElement!=l){l.disabled=st<2;l.innerHTML=st<2?`<option>${st?'other 0 V note':'no sweep yet'}</option>`:`<option value="0">off</option><option value="1"${st==3?' selected':''}>on</option>`;}}}
async function setOct(o,v){if(await post('/api/set?ch='+o+'&octave='+v))toast('V/oct '+'AB'[o]+' plays '+(+v?Math.abs(v)+' octave'+(Math.abs(v)>1?'s':'')+(v>0?' higher':' lower'):'as written'));}
function drawOct(l){for(const o of [0,1]){const e=$('oct'+o);if(!e||document.activeElement==e)continue;
 if(!e.options.length)for(let i=4;i>=-4;i--)e.add(new Option((i>0?'+':'')+i,i));
 if(l)e.value=l[o];}}
function drawSw3(){if(S.bipolar===undefined)return;$('sw30').classList.toggle('on',!S.bipolar);$('sw31').classList.toggle('on',!!S.bipolar);}

function drawRack(){knN=0;$('rBtn').innerHTML=N8.map(btnCell).join('');$('rGate').innerHTML=N8.map(gateCell).join('');$('rCv').innerHTML=N8.map(cvCard).join('');
 $('ed').innerHTML=modPanel(SELM);$('rIo').innerHTML=(STRAIGHT?voctPanel(1)+voctPanel(0):voctPanel(0)+voctPanel(1))+adcPanel(0)+adcPanel(1);
 $('advBtn').textContent=ADV?'Hide advanced':'Advanced';$('rAdv').innerHTML=ADV?seqPanel(1)+seqPanel(2)+clockPanel()+midiPanel():'';drawSmp();
 ['ed','rIo','rAdv'].forEach(x=>initKnobs($(x)));N8.forEach(i=>drawScope(i,'c'));drawScope(SELM);drawSteps(SELM);drawSw3();}
// ---------------------------------------------------------------- cables (internal modulation)
function mods(){const l=[];for(let n=1;n<=NMOD;n++){const s=+V[`mod${n}.src`];if(s)l.push({n,src:s,cc:+V[`mod${n}.cc`],to:+V[`mod${n}.to`],param:+V[`mod${n}.param`],amount:+V[`mod${n}.amount`]});}return l;}
const srcName=x=>x.src==1?'CC '+x.cc:modSrcName(x.src);
const PUNIT=['Hz','V','V','ms','ms','%','ms','V','V','%'],PDEF=[5,2.5,2.5,500,500,50,500,5,5,50],PMAX=[50,10,10,5000,5000,100,5000,10,10,100];
const amtText=x=>(x.amount>0?'+':'')+(Math.abs(x.amount)>=100?Math.round(x.amount):x.amount.toFixed(2))+' '+PUNIT[x.param];
// ---------------------------------------------------------------- the patch-cable view
// Ports: {id, x, y, dir: 'out'|'in', kind: 'trig'|'pitch'|'mod'|'modin'|'trigin'|'vin'|'jack', ...}
const PORTS={};let DRAG=null,SEL=null;
const NS='http://www.w3.org/2000/svg';
function port(id,x,y,dir,kind,label,extra){PORTS[id]=Object.assign({id,x,y,dir,kind},extra||{});
 const tx=dir=='out'?x-12:x+12,anchor=dir=='out'?'end':'start';
 return `<g class="port" data-p="${id}"><text x="${tx}" y="${y+4}" text-anchor="${anchor}">${label}</text><circle class="o" cx="${x}" cy="${y}" r="7"/><circle cx="${x}" cy="${y}" r="3" style="fill:var(--panel2)"/><circle id="pl_${id}" cx="${x}" cy="${y}" r="2" fill="none"/></g>`;}
// v3.21 patch editor, laid out like the front panel: buttons + GATE jacks along the top,
// CV / V/oct / audio jacks along the bottom, software sources (MIDI, clock, sequencer) on the
// left, and the modules that are in use free in the space between (drag them; positions are
// kept in this browser). Adding a module = giving one of the 16 places a function.
// The drawing always fills the window (v3.24.4): its height is fixed (1120 units, scaled to the window
// height) and its width PW follows from the shape of the window, so a wide screen gives more room.
let PW=1240;
const COLX=i=>72+i*(PW-144)/7;  // the 8 panel columns, spread over the width
const WS={x0:10,y0:200,x1:1230,y1:880};  // the free space for modules (x1 follows PW)
function fitPatch(sv,H){const w=sv.clientWidth||1240,h=Math.max(780,innerHeight-60);PW=Math.max(1240,Math.round(w*H/h));WS.x1=PW-10;}
let NPOS=JSON.parse(localStorage.getItem('npos')||'{}');
const NW=260;  // module width in the editor
const defPos=i=>i=='q'?{x:WS.x0+20,y:WS.y0+290}:({x:WS.x0+20+(i%3)*Math.floor((WS.x1-WS.x0)/3),y:WS.y0+10+Math.floor(i/3)*140});
let TIDY=false,AP={};  // blocks that were never dragged: placed where there is room, see place()
// A position saved on a wider window is pulled back inside this one
const nodePos=id=>{const p=NPOS[id]||AP[id]||defPos(id[0]=='q'?'q':id[0]=='p'?10:id=='s2'?11:id=='s1'?9:FXB[id]?0:+id.slice(1));return {x:Math.min(WS.x1-NW-20,p.x),y:p.y};};  // id: 'm0'..'m15' = module, 's1' 's2' = sequencer, 'p0' = samples
// v3.55 MIDI in, the clock, pitch hold and the note gates were always there. Now they are blocks like the
// others: shown when a cable uses them or when you added them. t = their triggers, s = their sources.
const midiRows=()=>[...[1,2,3,4].flatMap(n=>{const t=[8,9,72,73][n-1],v=[1,2,7,8][n-1],s=[42,43,46,47][n-1];
  return n<=+V['midi.voices']||trigUsed(t)||srcUsed(s)||voctUsed(v)?[['m'+n+'g','trig',`Voice ${n} gate`,{trig:t}],['m'+n+'p','pitch',`Voice ${n} pitch`,{voct:v,src:s,mv:n}]]:[];}),
 ['mag','trig','Any note',{trig:10}],['mv1','mod','Velocity',{src:11}],['mmw','mod','Mod wheel',{src:10}],['mpb','mod','Pitch bend',{src:13}],
 ...[0,1,2,3].filter(k=>srcUsed(48+k)).map(k=>['cc'+k,'mod','',{src:48+k}]),...(mods().some(x=>x.src==1)?[['mcc','mod','CC (set on the cable)',{src:1}]]:[])];
const clkRows=()=>[['clk','Clock',11],['cdb','Downbeat',63],...[0,1,2,3].map(k=>['co'+k,'',80+k]),...[['cd0','4 bars',64],['cd1','1/2',65],['cd2','1/4',66],['cd3','1/8',67],['cd4','1/16',68],['cd5','1/32',69],['cd6','1/8 triplet',70],['cd7','1/16 triplet',71]].filter(p=>trigUsed(p[2]))];
const voctUsed=v=>+V['voct.a']==v||+V['voct.b']==v,GIN=['gatein.clock','gatein.reset','gatein.run'];
// ---- v3.58 more than one cable into a trigger input (joins.h on the module works the same way)
// The first cable is the setting of the input itself, the others are in 'joins': two hex pairs per cable, 1 + input
// and trigger. JIN = the inputs in the module's order; z: the setting counts from 1, because 0 is "no cable" there.
const JIN=[...['gate','inb','retrig'].flatMap(f=>N8.map(i=>({k:K(i,f),z:f=='retrig',m:i,f}))),...N8.map(i=>({k:`pad${i+1}.trig`,p:i})),...TIN.map(t=>({k:t.k,t})),...GIN.map(k=>({k,z:1})),...['gate','inb','retrig'].flatMap(f=>N8.map(i=>({k:K(i+8,f),z:f=='retrig',m:i+8,f})))];
const jIn=k=>JIN.findIndex(d=>d.k==k),jFirst=(n,W=V)=>{const d=JIN[n],v=+W[d.k];return d.z?(v?v-1:NOTRIG):v;},jSet=(n,t)=>({[JIN[n].k]:JIN[n].z?(t==NOTRIG?0:t+1):t});
const joinList=(W=V)=>((W.joins||'').match(/..../g)||[]).map((h,s)=>({s,to:parseInt(h.slice(0,2),16)-1,src:parseInt(h.slice(2),16)})).filter(j=>j.to>=0&&j.to<JIN.length);
const joinText=a=>{const x=v=>v.toString(16).padStart(2,'0'),r=[];a.forEach(j=>r[j.s]=x(j.to+1)+x(j.src));return Array.from(r,h=>h||'0000').join('');};
const jName=n=>{const d=JIN[n];return d.f?(d.f=='retrig'?'restart of ':d.f=='inb'?'input B of ':val(d.m,'mode')==M.LOGIC?'input A of ':'trigger of ')+mName(d.m):d.p!==undefined?'pad '+(d.p+1):d.t?tinName(d.t):{'gatein.clock':'clock in','gatein.reset':'clock reset','gatein.run':'clock run'}[d.k];};
// The id of the dot, and what sits on it
const jPort=n=>{const d=JIN[n];return d.f?{gate:'t',inb:'b',retrig:'r'}[d.f]+d.m:d.p!==undefined?(isPly(d.p)?'u'+d.p+'t':'p'+d.p):d.t?d.t.id:['gck','grs','grn'][n-52];};
const joinsAt=k=>joinList().filter(j=>JIN[j.to].k==k);
// Goes with every change: cables from or to something that is gone go too, and an input that loses its first cable gets the next one
const jTakes=(f,m,op)=>f=='gate'?usesTrig(m)&&m!=M.MPIT:f=='inb'?m==M.LOGIC&&op<=4:m==M.ENV||m==M.LFOG;
function joinTidy(o){const W={...V,...o},all=joinList(W);if(!all.length)return o;const off=i=>!+W[K(i,'mode')],l=[];
 for(const j of all){const d=JIN[j.to],t=j.src,from=tMod(t);
  if(t==NOTRIG||t>107||(from>=0&&off(from))||(d.f&&!jTakes(d.f,+W[K(d.m,'mode')],+W[K(d.m,'op')]))||(j.to>51&&j.to<55&&t>7))continue;
  if(jFirst(j.to,W)==NOTRIG){Object.assign(o,jSet(j.to,t));Object.assign(W,o);continue;}
  if(jFirst(j.to,W)!=t&&!l.some(x=>x.to==j.to&&x.src==t))l.push(j);}
 const h=joinText(l);if(h!=(W.joins||'').replace(/(0000)+$/,''))o.joins=h;return o;}
// Another cable into input n. What to send, or null when it can't. The gate that a drum pad has by itself makes place for the first real cable
function joinAdd(n,t,id){const f=jFirst(n),p=JIN[n].p;if((f===p&&!isPly(p)&&!joinsAt(JIN[n].k).length)||f==t||f==NOTRIG||V.joins===undefined||!CABS.some(c=>c[1]==id))return jSet(n,t);
 const a=joinList();if(a.some(j=>j.to==n&&j.src==t))return {};const s=Array.from({length:12},(_,i)=>i).find(i=>!a.some(j=>j.s==i));
 if(s===undefined){toast('12 extra cables is the most: remove one first');return null;}
 return {joins:joinText([...a,{s,to:n,src:t}])};}
async function plugTrig(k,t,id,say){const o=joinAdd(jIn(k),t,id);if(!o)return;await setMany(o);const c=joinsAt(k).length+1;toast(c>1?`${say}. ${c} cables here now: each of them does it`:say);render();}
// Takes out the extra cables from these triggers (a block that goes away), or into these inputs
function joinClear(o,gone){const a=joinList(),l=a.filter(j=>!gone(j));if(l.length<a.length)o.joins=joinText(l);}
const padFree=i=>isPly(i)||joinsAt(`pad${i+1}.trig`).length?NOTRIG:i;  // a drum pad without a cable listens to its own gate
const FXB={I0:{n:'MIDI in',c:'--gate',t:[8,9,10,72,73],s:[1,10,11,12,13,42,43,44,45,46,47,48,49,50,51],v:[1,2,7,8],h:()=>68+24*midiRows().length,say:'drag "Voice 1 pitch" to a V/oct jack and "Voice 1 gate" to an envelope'},
 K0:{n:'Clock',c:'--clk',t:[11,...Array.from({length:9},(_,k)=>63+k),80,81,82,83],s:[],v:[],h:()=>40+24*clkRows().length,say:'drag an output to a trigger, choose how often on the block'},
 G0:{n:'V/oct note gates',c:'--pitch',t:[14,15],s:[],v:[],h:()=>92,say:'high while the note on that V/oct jack plays, whoever plays it'},
 H0:{n:'Pitch hold',c:'--pitch',t:[],s:[],v:[],h:()=>68,say:'keeps your oscillator in tune, for a V/oct jack that nothing else plays'}};
const fxShown=id=>{const b=FXB[id];return !!NPOS[id+'on']||b.t.some(trigUsed)||b.s.some(srcUsed)||b.v.some(voctUsed)||(id=='K0'&&GIN.some(k=>+V[k]));};
function addFx(id,x,y){if(fxShown(id))return toast(`${FXB[id].n} is already here`);NPOS[id+'on']=1;
 if(x!==undefined)NPOS[id]={x:Math.max(WS.x0,Math.min(WS.x1-NW-20,x-NW/2)),y:Math.max(WS.y0,Math.min(WS.y1-nodeH(id),y-20))};keepPos();render();toast(`${FXB[id].n} added: ${FXB[id].say}`);}
// Takes out every cable that comes from these triggers and sources
async function removeFx(id){const b=FXB[id],o={},g=t=>b.t.includes(+t);delete NPOS[id+'on'];delete NPOS[id];
 M16.forEach(i=>{if(usesTrig(val(i,'mode'))&&val(i,'mode')!=M.MPIT&&g(val(i,'gate')))o[K(i,'gate')]=NOTRIG;if(g(val(i,'retrig')-1))o[K(i,'retrig')]=0;if(val(i,'op')!=9&&g(val(i,'inb')))o[K(i,'inb')]=NOTRIG;if(i>7)return;const k=`pad${i+1}.trig`;if(g(V[k]))o[k]=padFree(i);});
 TIN.forEach(x=>{if(g(V[x.k]))o[x.k]=NOTRIG;});mods().forEach(x=>{if(b.s.includes(x.src))o[`mod${x.n}.src`]=0;});pinClear(o,b.s);jackClear(o,b.t,b.s);
 ['voct.a','voct.b'].forEach(k=>{if(b.v.includes(+V[k]))o[k]=0;});if(id=='K0')GIN.forEach(k=>o[k]=0);joinClear(o,j=>g(j.src)||(id=='K0'&&j.to>51&&j.to<55));keepPos();if(Object.keys(o).length)await setMany(o);closePop();}
function fxPop(ev,id){if(DRAG||Date.now()-dragEnd<300)return;const p=id=='I0'?midiPanel():id=='K0'?clockPanel():'';
 pop(ev,`<div style="width:300px">${p?p.replace('style="','style="border:none;background:none;width:auto;'):`<b>${FXB[id].n.toUpperCase()}</b><p class="hint small">${id=='G0'?'High while a note plays on that V/oct jack, whoever plays it: MIDI, a sequencer or a module.':'Measures the oscillator on the audio in and corrects its V/oct a little, so it stays on its note. Turn it on under Menu, Tuning, Pitch hold on the module.'}</p>`}<div class="row"><button class="bad" onclick="removeFx('${id}')">Remove ${FXB[id].n}</button></div></div>`);}
const drumMod=()=>M16.findIndex(i=>val(i,'mode')==M.DRUM);  // the first Drums module also has an output per drum
const nodeH=id=>FXB[id]?FXB[id].h():id[0]=='x'?92:id[0]=='c'?236:id[0]=='k'?212:id[0]=='u'||id[0]=='s'?140:id[0]=='q'?282:id[0]=='p'?44+24*Math.max(1,8-plys().length):id=='m'+drumMod()?128:92;
// The two sequencers are blocks in the editor too: shown when something uses them, or when added
const seqUsed=n=>trigUsers(11+n).length>0||seqJacks(n).length>0||tinUsed('s'+n)||tinUsers(11+n).length>0||srcUsed(39+n)||(n==2&&!!+V['seq2.on'])||N8.some(i=>V[`pad${i+1}.file`]&&+V[`pad${i+1}.trig`]==11+n)||(n==1&&M16.some(i=>val(i,'mode')==M.SEQP));
const seqShown=n=>seqUsed(n)||!!NPOS['s'+n+'on'];
const keepPos=()=>{posStore();posUndo();};
function addSeq(x,y){const n=!seqShown(1)?1:!seqShown(2)?2:0;if(!n)return toast('Both sequencers are already here');NPOS['s'+n+'on']=1;
 if(x!==undefined)NPOS['s'+n]={x:Math.max(WS.x0,Math.min(WS.x1-NW-20,x-NW/2)),y:Math.max(WS.y0,Math.min(WS.y1-140,y-20))};keepPos();
 if(n==2)setv('seq2.on',1).then(render);else render();toast(`Sequencer ${n} added: drag its gate and pitch to where you want them, click it to edit the steps`);}
async function removeSeq(n){const o={},t=11+n;M16.forEach(i=>{if(val(i,'gate')==t)o[K(i,'gate')]=NOTRIG;if(val(i,'retrig')==t+1)o[K(i,'retrig')]=0;if(val(i,'inb')==t)o[K(i,'inb')]=NOTRIG;if(n==1&&val(i,'mode')==M.SEQP)o[K(i,'mode')]=0;});
 [0,1].forEach(j=>{if(vSeq(j)==n)o[j?'voct.b':'voct.a']=0;});TIN.forEach(x=>{if(x.b=='s'+n||+V[x.k]==t)o[x.k]=NOTRIG;});N8.forEach(i=>{const k=`pad${i+1}.trig`;if(+V[k]==t)o[k]=padFree(i);});pinClear(o,[39+n]);mods().forEach(x=>{if(x.src==39+n)o[`mod${x.n}.src`]=0;});if(n==2)o['seq2.on']=0;joinClear(o,j=>j.src==t||(JIN[j.to].t||{}).b=='s'+n);delete NPOS['s'+n+'on'];keepPos();jackClear(o,[t],[39+n]);if(Object.keys(o).length)await setMany(o);closePop();}

const srcUsed=x=>pinUsed(x)||mods().some(c=>c.src==x)||N8.some(j=>onJack(j,2,x));
// v3.38: two more MIDI blocks. c0 = 8 outputs with a CC you choose, k0 = single keys and program changes
const CCS=[52,53,54,55,56,57,58,59],KEYT=[74,75,76,77,78,79];
const ccShown=()=>CCS.some(srcUsed)||!!NPOS.c0on,keyShown=()=>KEYT.some(trigUsed)||!!+V['midi.pcload']||!!NPOS.k0on;
function addMidi(id,x,y){if(id=='c0'?ccShown():keyShown())return toast('That block is already here');NPOS[id+'on']=1;
 if(x!==undefined)NPOS[id]={x:Math.max(WS.x0,Math.min(WS.x1-NW-20,x-NW/2)),y:Math.max(WS.y0,Math.min(WS.y1-nodeH(id),y-20))};keepPos();render();
 toast(id=='c0'?'MIDI CC added: choose a CC per output and drag it to where you want it':'MIDI keys added: choose a key or a program per output, each one is a trigger');}
async function removeMidi(id){const o={},c=id=='c0',gone=t=>!c&&KEYT.includes(+t);delete NPOS[id+'on'];keepPos();
 if(c){mods().forEach(x=>{if(CCS.includes(x.src))o[`mod${x.n}.src`]=0;});pinClear(o,CCS);jackClear(o,[],CCS);}
 else{o['midi.pcload']=0;joinClear(o,j=>gone(j.src));jackClear(o,KEYT,[]);TIN.forEach(x=>{if(gone(V[x.k]))o[x.k]=NOTRIG;});
  M16.forEach(i=>{if(gone(val(i,'gate')))o[K(i,'gate')]=NOTRIG;if(gone(val(i,'retrig')-1))o[K(i,'retrig')]=0;if(gone(val(i,'inb')))o[K(i,'inb')]=NOTRIG;if(i>7)return;const k=`pad${i+1}.trig`;if(gone(V[k]))o[k]=padFree(i);});}
 if(Object.keys(o).length)await setMany(o);closePop();}
function midiPop(ev,id){if(DRAG||Date.now()-dragEnd<300)return;pop(ev,`<div style="width:260px"><b>${id=='c0'?'MIDI CC':'MIDI KEYS'}</b><p class="hint small">${id=='c0'?'Each output follows one CC, 0 to full. Drag it to a CV jack or into a module.':'A key is high while you hold it. A program change gives a short pulse. "Program loads patch": program 1 loads the first patch of your patch list, and so on.'}</p><div class="row"><button class="bad" onclick="removeMidi('${id}')">Remove block</button></div></div>`);}
// A menu on a block. The 128 CCs and keys are only filled in when you open one: the drawing is made
// again on every step while you drag a block, and that would be thousands of options.
const fsel=(x,y,w,title,k,list,more='')=>`<foreignObject x="${x}" y="${y-11}" width="${w+4}" height="27"><select class="fsel" data-k="${k}" title="${title}" style="width:${w}px;padding:1px 3px;font-size:12px" onchange="setv('${k}',this.value).then(render)" ${more}>${list}</select></foreignObject>`;
const CCN={1:'mod wheel',2:'breath',5:'glide time',7:'volume',10:'pan',11:'expression',64:'sustain pedal',71:'resonance',72:'release',73:'attack',74:'cutoff',91:'reverb',93:'chorus'};
const LONG={cc:n=>'CC '+n+(CCN[n]?' '+CCN[n]:''),note:n=>note(n),pc:n=>'program '+(n+1)};
const lsel=(x,y,w,title,k,kind)=>fsel(x,y,w,title,k,`<option value="${+V[k]}">${LONG[kind](+V[k])}</option>`,`onfocus="longFill(this,'${kind}')" onpointerdown="longFill(this,'${kind}')"`);
function longFill(e,kind){if(e.options.length<2)e.innerHTML=Array.from({length:128},(_,n)=>`<option value="${n}"${n==+V[e.dataset.k]?' selected':''}>${LONG[kind](n)}</option>`).join('');}
// v3.39 the distortion: pads that are patched into it go out through it. Its settings are a pop-up.
async function addDist(x,y){if(+V['dist.on'])return toast('There is one distortion, and it is already here');
 if(x!==undefined)NPOS.x0={x:Math.max(WS.x0,Math.min(WS.x1-NW-20,x-NW/2)),y:Math.max(WS.y0,Math.min(WS.y1-nodeH('x0'),y-20))};keepPos();
 await setMany({'dist.on':1,'dist.pads':0,'dist.out':3});render();toast('Distortion added: drag the out of the samples or a sample player into it, and its out to a jack');}
async function removeDist(){const js=[0,1,2].filter(distOn);await setMany({'dist.on':0,'dist.pads':0,'dist.out':3,'dist.drive_in':0});await jacksFree(js);closePop();}
function distFill(){const c='var(--pitch)',on=+V['dist.on'],pc=(k,l,min=0)=>knob({k:'dist.'+k,min,max:1,step:.01,f:v=>Math.round(v*100)+' %',label:l,col:c}),re='.then(()=>{distFill();render();})';
 $('pop').innerHTML=`<span class="x" onclick="closePop()">&times;</span><div style="width:330px"><b>DISTORTION</b>${!on?`<p class="hint small">For the drum samples: the pads you choose go through it.</p><div class="row"><button class="pri" onclick="setMany({'dist.on':1,'dist.pads':${N8.reduce((m,i)=>m|(V[`pad${i+1}.file`]?1<<i:0),0)||255},'dist.out':${+V['dist.out']==3?0:+V['dist.out']},...jackFor(${+V['dist.out']==3?0:+V['dist.out']})})${re}">Turn on</button></div>`
 :`<div class="seg" style="margin-top:8px">${C['dist.type'].map((t,n)=>`<span class="${n==+V['dist.type']?'on':''}" onclick="setv('dist.type',${n})${re}">${t}</span>`).join('')}</div>
  <div style="display:grid;gap:9px;margin-top:12px">${pc('drive','drive')}${pc('mix','mix')}${pc('level','level')}${+V['dist.drive_in']?pc('drive_amt',modSrcName(+V['dist.drive_in']).slice(0,9),-1):''}</div>
  <div class="row"><span class="hint small">pads</span>${N8.map(i=>`<span class="chip${inDist(i)?' on':''}" title="${esc(V[`pad${i+1}.file`]||'')}" onclick="setv('dist.pads',${+V['dist.pads']^1<<i})${re}">${i+1}</span>`).join('')}</div>
  <div class="trig">out <select onchange="setMany({'dist.out':this.value,...jackFor(this.value)})${re}">${opts(C['dist.out'],0,+V['dist.out'])}</select></div>
  <div class="row"><button class="bad" onclick="removeDist()">Remove distortion</button></div>`}</div>`;initKnobs($('pop'));}
function distPop(ev){if(DRAG||Date.now()-dragEnd<300)return;pop(ev,'<div style="width:330px;height:330px"></div>');distFill();}
// The modules, in groups by what they do
const PAL=[['Sources',[['I0','MIDI in'],['c0','MIDI CC'],['k0','MIDI keys + program'],[M.MPIT,'MIDI pitch'],[M.NOISE,'Noise'],[M.FIX,'Fixed voltage']]],
 ['Modulation',[[M.LFOG,'LFO'],[M.ENV,'Envelope'],[M.SH,'Sample & hold']]],
 ['Rhythm',[['K0','Clock'],['seq','Sequencer'],['dsq','Drum sequencer'],[M.SEQP,'Seq pitch'],[M.CLK,'Clock out'],[M.EUC,'Euclid rhythm'],[M.DRUM,'Drum pattern']]],
 ['Sound',[['ply','Sample player'],['smp','Drum samples'],['x0','Distortion']]],
 ['Utilities',[[M.LOGIC,'Logic gate'],[M.QUANT,'Quantizer'],[M.WOB,'Wobble'],[M.GATE,'Gate copy'],['G0','V/oct note gates'],['H0','Pitch hold']]]];
const PALC={I0:'var(--gate)',K0:'var(--clk)',G0:'var(--pitch)',H0:'var(--pitch)',seq:'var(--clk)',dsq:'var(--clk)',smp:'var(--pitch)',ply:'var(--pitch)',x0:'var(--pitch)',c0:'var(--gate)',k0:'var(--gate)'};
function palAdd(d,x,y){return FXB[d]?addFx(d,x,y):d=='x0'?addDist(x,y):d=='seq'?addSeq(x,y):d=='smp'?addSmp(x,y):d=='ply'?addPlayer(x,y):d=='dsq'?addDrums(x,y):d=='c0'||d=='k0'?addMidi(d,x,y):+d?addModule(+d,x,y):0;}
function drawPalette(){const p=$('palette');if(!p)return;p.innerHTML=PAL.map(([g,l])=>`<div class="pg"><b>${g}</b>${l.map(([m,t])=>`<span draggable="true" style="--c:${PALC[m]||MHEX[m]}" data-m="${m}" onclick="palAdd('${m}')">+ ${t}</span>`).join('')}</div>`).join('');
 p.querySelectorAll('span').forEach(e=>e.addEventListener('dragstart',ev=>ev.dataTransfer.setData('text/plain',e.dataset.m)));}
const isPly=i=>!!+V[`pad${i+1}.solo`],plys=()=>N8.filter(isPly);  // pads with a block of their own, the sample players
const smpShown=()=>N8.some(i=>V[`pad${i+1}.file`]&&!isPly(i))||(smpJack()&&!plys().length)||!!NPOS.p0on;
const PIN=['pitch','stretch','decay','drive'],PINL=['pitch','length','decay','drive'],PINU=['st','x2','x2',''],PINM=[60,2,5,1];  // the inputs of a player
const pinV=(i,k)=>+V[`pad${i+1}.${PIN[k]}_in`],pinUsed=src=>N8.some(i=>PIN.some((_,k)=>pinV(i,k)==src))||+V['dist.drive_in']==src;
function pinClear(o,srcs){if(srcs.includes(+V['dist.drive_in']))o['dist.drive_in']=0;N8.forEach(i=>PIN.forEach((n,k)=>{if(srcs.includes(pinV(i,k)))o[`pad${i+1}.${n}_in`]=0;}));}
async function addPlayer(x,y){const i=[7,6,5,4,3,2,1,0].find(i=>!V[`pad${i+1}.file`]&&!isPly(i))??-1;if(i<0)return toast('All 8 sample pads are in use');
 if(x!==undefined)NPOS['u'+i]={x:Math.max(WS.x0,Math.min(WS.x1-NW-20,x-NW/2)),y:Math.max(WS.y0,Math.min(WS.y1-nodeH('u'),y-20))};else{delete NPOS['u'+i];delete AP['u'+i];}keepPos();
 const p=`pad${i+1}.`;await setMany({[p+'solo']:1,[p+'keep']:1,[p+'trig']:NOTRIG,[p+'out']:3});if(!SMP)await loadSmp();render();plyPop({clientX:innerWidth/2-160,clientY:140},i);}
async function removePlayer(i){const p=`pad${i+1}.`,o={[p+'file']:'',[p+'solo']:0,[p+'keep']:0,[p+'trig']:i,[p+'out']:0,[p+'semis']:0,[p+'stretch']:1,[p+'attack']:0,[p+'decay']:4000,[p+'drive']:0};
 PIN.forEach(n=>o[p+n+'_in']=0);if(inDist(i))o['dist.pads']=+V['dist.pads']&~(1<<i);const js=[0,1,2].filter(j=>plyOn(i,j)||distOn(j));await setMany(o);await jacksFree(js);closePop();toast('Sample player removed');}
const plyOn=(i,j)=>dOn(j)&&!inDist(i)&&!!(outM(V[`pad${i+1}.out`])>>j&1);  // player i sounds on place j
async function jacksFree(js){const o={};for(const j of js)if(dOn(j)&&!(distOn(j)&&+V['dist.pads'])&&!N8.some(i=>(isPly(i)||V[`pad${i+1}.file`])&&plyOn(i,j)))Object.assign(o,j==2?plugJack(smpCv(),-1):{[j?'voct.b':'voct.a']:0});if(Object.keys(o).length)await setMany(o);}
// The settings of a player: a pop-up that draws itself again after a choice
function plyFill(i){const k='pad'+(i+1)+'.',f=V[k+'file']||'',c='var(--pitch)',names=SMP?SMP.files.map(x=>x.name):[],re=`.then(()=>plyFill(${i}))`;if(f&&!names.includes(f))names.unshift(f);
 const ins=PIN.map((n,q)=>pinV(i,q)?`<div class="trig">${PINL[q]} in: <b>${modSrcName(pinV(i,q))}</b></div>`+knob({k:k+n+'_amt',min:-PINM[q],max:PINM[q],step:q==3?.01:q?.1:1,f:v=>(v>0?'+':'')+(q==3?Math.round(v*100)+' %':q?v.toFixed(1)+' x2':Math.round(v)+' st'),label:'amount',col:'var(--mod)'}):'').join('');
 $('pop').innerHTML=`<span class="x" onclick="closePop()">&times;</span><div style="width:330px"><b>SAMPLE PLAYER</b> <span class="hint small">pad ${i+1}</span>
  <div class="row"><select title="sample" style="flex:1" onchange="setPad(${i},this.value)${re}"><option value="">(choose a sample)</option>${names.map(n=>`<option${n==f?' selected':''}>${esc(n)}</option>`).join('')}</select><button onclick="playPad(${i})"${f?'':' disabled'}>&#9654; play</button></div>
  ${names.length?'':'<p class="hint small">No samples on the SD card yet: add them under Rack, Samples.</p>'}
  <div style="display:grid;gap:9px;margin-top:12px">${knob({k:k+'semis',min:-24,max:24,step:1,f:v=>(v>0?'+':'')+v+' st',label:'pitch',col:c})}${fxKnobs(i)}${knob({k:k+'level',min:0,max:1,step:.01,f:v=>(v*100).toFixed(0)+' %',label:'level',col:c})}</div>${keepSel(i)}
  <div class="trig">trigger <select onchange="setv('${k}trig',this.value).then(()=>{plyFill(${i});drawPatch();})">${trigOpts(+V[k+'trig'])}</select></div>${ins}
  <div class="row"><button class="bad" onclick="removePlayer(${i})">Remove player</button></div></div>`;initKnobs($('pop'));}
function plyPop(ev,i){if(DRAG||Date.now()-dragEnd<300)return;pop(ev,'<div style="width:330px;height:420px"></div>');plyFill(i);if(!SMP)loadSmp().then(()=>plyFill(i));}
function addSmp(x,y){if(smpShown())return toast('The samples block is already here');NPOS.p0on=1;if(x!==undefined)NPOS.p0={x:Math.max(WS.x0,Math.min(WS.x1-NW-20,x-NW/2)),y:Math.max(WS.y0,Math.min(WS.y1-nodeH('p0'),y-20))};
 keepPos();render();toast('Samples added: patch triggers into the pads and its output to a V/oct jack, click it to choose the sounds');}
function toSmp(){location.hash='#rack';setTimeout(async()=>{if(!SMP)await loadSmp();$('rSmp').scrollIntoView({behavior:'smooth',block:'center'});},100);}
// A new module takes one of the 16 places, but has no cables at all: no gate, no CV jack. Places 3, 4, 7, 8, 11, 12, 15, 16
// work in -5..+5 V (best for an LFO or S&H), the others in 0..10 V. From the back, so that the slots of
// CV 1, 2.. stay free for the rack.
const FULL='All 16 modules are in use: remove one first (click it, then Remove)';
async function addModule(m,x,y){const sw=m==M.LFO||m==M.LFOG||m==M.SH||m==M.NOISE||m==M.MPIT||m==M.QUANT||m==M.WOB,i=(sw?[7,6,3,2,15,14,11,10,5,4,1,0,13,12,9,8]:[5,4,1,0,13,12,9,8,7,6,3,2,15,14,11,10]).find(k=>!val(k,'mode'))??-1;
 if(i<0)return toast(FULL);
 if(x!==undefined)NPOS['m'+i]={x:Math.max(WS.x0,Math.min(WS.x1-NW-20,x-NW/2)),y:Math.max(WS.y0,Math.min(WS.y1-92,y-20))};
 else{delete NPOS['m'+i];delete AP['m'+i];}
 keepPos();
 const o={[K(i,'mode')]:m};if(onJ(i)==i)o[K(i,'jack')]=8;if(usesTrig(m))o[K(i,'gate')]=m==M.MPIT?8:NOTRIG;if(m==M.LOGIC)o[K(i,'inb')]=NOTRIG;
 if(m==M.WOB)Object.assign(o,newWob(i));if(m==M.DRUM||m==M.EUC)o[K(i,'div')]=14;  // rhythms count in 1/16 steps
 await setMany(o);
 toast(`${mName(i)} added, nothing plugged in yet: `+(m==M.SH?'drag a gate, button or clock to its "trig"; its "out" goes to a CV jack or into another module':(m==M.MPIT?'choose the voice on the block and ':m==M.QUANT||m==M.WOB?'drag a pitch or a voltage to its "in", and ':m==M.LOGIC?'drag gates, buttons or a clock to A and B, and ':usesTrig(m)&&m!=M.LFOG?'drag a trigger to its "trig" and ':'drag ')+'its "out" to a CV jack or another module'));render();}
async function removeModule(i){const nm=mName(i),o={[K(i,'mode')]:0,[K(i,'gate')]:i<8?i:NOTRIG},T=tAll(i),S_=sAll(i),mine=t=>T.includes(+t),gone=x=>x.to==i||S_.includes(x.src);
 mods().filter(gone).forEach(x=>{o[`mod${x.n}.src`]=0;if(!mods().some(y=>shIn(y,x.to)&&!gone(y)))shFree(x.to,o);});
 M16.forEach(j=>{if(j==i)return;if(mine(val(j,'gate')))o[K(j,'gate')]=NOTRIG;if(val(j,'op')!=9&&mine(val(j,'inb')))o[K(j,'inb')]=NOTRIG;if(mine(val(j,'retrig')-1))o[K(j,'retrig')]=0;});
 N8.forEach(j=>{if(onJ(j)==i&&j!=i)o[K(j,'jack')]=8;const k=`pad${j+1}.trig`;if(mine(V[k]))o[k]=isPly(j)?NOTRIG:j;});TIN.forEach(x=>{if(mine(V[x.k]))o[x.k]=NOTRIG;});
 pinClear(o,S_);jackClear(o,T,S_);['voct.a','voct.b'].forEach(k=>{if(+V[k]==9+i)o[k]=0;});if(i<8&&onJ(i)<0)o[K(i,'jack')]=i;
 await setMany(o);closePop();toast(`${nm} removed`);}
// v3.26: every block that is shown and has no place yet gets the first free spot, so they never lie on each other
function place(){const ids=[...Object.keys(FXB).filter(fxShown),...[1,2].filter(seqShown).map(n=>'s'+n),...(dseqUsed()?['q0']:[]),...(smpShown()?['p0']:[]),...(+V['dist.on']?['x0']:[]),...(ccShown()?['c0']:[]),...(keyShown()?['k0']:[]),...plys().map(i=>'u'+i),...M16.filter(i=>val(i,'mode')).map(i=>'m'+i)];
 for(const k in AP)if(!ids.includes(k)||NPOS[k])delete AP[k];
 if(ids.length>1&&!ids.some(k=>NPOS[k]||AP[k]))TIDY=true;  // nothing has a place yet: lay it all out at once
 const at=ids.filter(k=>NPOS[k]||AP[k]).map(k=>({...nodePos(k),h:nodeH(k)}));
 for(const k of ids){if(NPOS[k]||AP[k])continue;const h=nodeH(k);
  // sources down the left side, the modules in the columns beside them
  const src=!'mupx'.includes(k[0]),spots=[],X=[];for(let x=WS.x0+20;x+NW<=WS.x1-20;x+=NW/4)X.push(x);
  if(src)for(const x of X)for(let y=WS.y0+10;y+h<=WS.y1;y+=16)spots.push([x,y]);
  else for(const far of [1,0])for(let y=WS.y0+10;y+h<=WS.y1;y+=16)for(const x of X)if(!far||x>=WS.x0+NW+80)spots.push([x,y]);
  const p=spots.find(([x,y])=>at.every(b=>x>=b.x+NW+50||x+NW+50<=b.x||y>=b.y+b.h+16||y+h+16<=b.y));
  if(p){AP[k]={x:p[0],y:p[1]};at.push({x:p[0],y:p[1],h});}}}
function drawPatch(){const sv=$('pv');for(const k in PORTS)delete PORTS[k];let h='<defs></defs>';const H=1120;fitPatch(sv,H);place();
 // ---- the panel: top row (buttons, gate jacks)
 h+=`<rect class="panelrow" x="${COLX(0)-60}" y="6" width="${COLX(7)-COLX(0)+120}" height="170" rx="3"/><rect class="panelrow" x="${COLX(0)-60}" y="${H-230}" width="${COLX(7)-COLX(0)+120}" height="222" rx="3"/><!--cabs--><text x="${COLX(0)-50}" y="24" class="small" style="fill:var(--dim);letter-spacing:2px">BUTTONS</text>`;
 // the function under a button or next to a gate's name; clicking opens a menu to change it
 const fnText=(k,skip)=>{const f=+V[k+'.func'],n=+V[k+'.semis'];return f==skip?'':FN_SHORT(f)+(isTr(f)?' '+(n>0?'+':'')+n:'');};
 for(let b=0;b<8;b++){const x=COLX(b),fn=fnText('btn'+(b+1),-1);
  h+=`<g class="blk ctl" style="cursor:pointer" onclick="ctlPop(event,'btn${b}')"><rect x="${x-13}" y="30" width="26" height="22" rx="3" style="fill:var(--raise2);stroke:var(--ring)"/><text x="${x}" y="45" text-anchor="middle" style="font-size:11px">${b+1}</text>
   <text x="${x}" y="66" text-anchor="middle" class="small" style="fill:var(--dim);font-size:10px">${fn}</text></g>`;
  h+=port('bt'+b,x,82,'out','trig','',{trig:34+b,src:24+b});}
 for(let g=0;g<8;g++){const x=COLX(g);const gf=fnText('gate'+(g+1),11);h+=`<g class="ctl" style="cursor:pointer" onclick="ctlPop(event,'gate${g}')"><text x="${x}" y="114" text-anchor="middle" style="font-size:${gf.length>8?9:11}px;fill:var(--txt)">GATE ${g+1}${gf?`<tspan style="fill:var(--dim)"> ${gf}</tspan>`:''}</text>
  <circle cx="${x}" cy="134" r="11" style="fill:var(--jack);stroke:var(--ring)" stroke-width="4"/></g>`;h+=port('g'+g,x,160,'out','trig','',{trig:g,gate:g,src:32+g});}
 // ---- the free space + the modules in use
 h+=`<rect x="${WS.x0}" y="${WS.y0-8}" width="${WS.x1-WS.x0}" height="${WS.y1-WS.y0+8}" rx="3" style="fill:none;stroke:var(--line);stroke-dasharray:4 4" id="ws"/>`;
 let used=0;
 for(const id in FXB){if(!fxShown(id))continue;used++;const {x,y:yy}=nodePos(id),PX=x+NW,b=FXB[id];
  h+=`<g class="blk mblk" data-n="${id}"><rect class="b" x="${x}" y="${yy}" width="${NW}" height="${nodeH(id)}"/><rect x="${x}" y="${yy}" width="${NW}" height="3" fill="${cssv(b.c)}"/><text x="${x+16}" y="${yy+22}" style="font-weight:800">${b.n.toUpperCase()}</text></g>`;
  if(id=='I0'){h+=`<text x="${x+16}" y="${yy+46}" class="small" style="fill:var(--dim)">channel</text>`+fsel(x+66,yy+42,56,'MIDI channel','midi.channel',opts(['all',...Array.from({length:16},(_,k)=>k+1)],0,+V['midi.channel']))
    +`<text x="${x+138}" y="${yy+46}" class="small" style="fill:var(--dim)">voices</text>`+fsel(x+182,yy+42,48,'how many keys at the same time, each with its own pitch','midi.voices',opts([1,2,3,4],1,+V['midi.voices']));
   midiRows().forEach((p,k)=>{const y=yy+70+k*24;h+=port(p[0],PX,y,'out',p[1],p[2],p[3]);if(/^cc\d/.test(p[0]))h+=lsel(x+90,y,150,'which CC','midi.cc'+(+p[0][2]+1),'cc');});}
  else if(id=='K0'){clkRows().forEach((p,k)=>{const y=yy+44+k*24;h+=port(p[0],PX,y,'out','trig',p[1],{trig:p[2]});if(p[0].slice(0,2)=='co')h+=fsel(x+138,y,102,'how often','clock.out'+(+p[0][2]+1),opts(C['out.div'],0,+V['clock.out'+(+p[0][2]+1)]));});
   [['gck','clock in'],['grs','reset'],['grn','run']].forEach((p,k)=>h+=port(p[0],x,yy+44+k*24,'in','gin',p[1],{key:GIN[k]}));}  // its inputs take a gate jack
  else if(id=='G0')h+=port('vag',PX,yy+44,'out','trig','V/oct A gate',{trig:14})+port('vbg',PX,yy+68,'out','trig','V/oct B gate',{trig:15});
  else h+=port('ph',PX,yy+44,'out','pitch','out',{voct:0});}
 for(const n of [1,2]){if(!seqShown(n))continue;used++;const {x,y:yy}=nodePos('s'+n),B=playBank(n),k=+V[bKey(n,B,'steps')],ns=allNotes(n,B),off=n==2&&!+V['seq2.on'],song=n==1&&+V['seq.source'],sw=Math.min(10.5,168/k);  // the steps always fit in the block
  h+=`<g class="blk mblk" data-n="s${n}"><rect class="b" x="${x}" y="${yy}" width="${NW}" height="140"/><rect x="${x}" y="${yy}" width="${NW}" height="3" fill="${cssv('--clk')}"/>
   <text x="${x+66}" y="${yy+24}" style="font-weight:800">SEQUENCER ${n}</text><text x="${x+66}" y="${yy+44}" class="small" style="fill:var(--dim)">${off?'off: follows sequencer 1':song?'plays the song':`bank ${B}: ${k} steps`}</text>
   ${Array.from({length:k},(_,s)=>`<rect x="${x+66+s*sw}" y="${yy+88-(ns[s]?6+Math.max(0,Math.min(22,(ns[s]-30)*.5)):2)}" width="${Math.max(1.5,sw-(sw<6?1:2))}" height="${ns[s]?6+Math.max(0,Math.min(22,(ns[s]-30)*.5)):2}" style="fill:${ns[s]?'var(--clk)':'var(--ring)'}"/>`).join('')}</g>`;
  h+=port('s'+n+'g',x+NW,yy+20,'out','trig','gate',{trig:11+n,seq:n});h+=port('s'+n+'p',x+NW,yy+42,'out','pitch','pitch',{seq:n,src:39+n});
  TIN.filter(t=>t.b=='s'+n).forEach((t,k)=>h+=port(t.id,x,yy+22+k*24,'in','tin',t.l,{key:t.k}));}
 if(dseqUsed()){used++;const {x,y:yy}=nodePos('q0'),P0=playPat(),n=+V[pSteps(P0)],w=132/n,mu=+V['drum.mutes'];
  h+=`<g class="blk mblk" data-n="q0"><rect class="b" x="${x}" y="${yy}" width="${NW}" height="${nodeH('q0')}"/><rect x="${x}" y="${yy}" width="${NW}" height="3" fill="${cssv('--clk')}"/><text x="${x+16}" y="${yy+24}" style="font-weight:800">DRUM SEQUENCER</text><text x="${x+NW-16}" y="${yy+24}" text-anchor="end" class="small" style="fill:var(--dim)">${+V['drum.on']?'pattern '+P0:'off'}</text>
   ${N8.map(l=>`<rect x="${x+36}" y="${yy+52+l*24}" width="132" height="1" style="fill:var(--line)"/>`+Array.from({length:n},(_,s)=>dHit(l,s,P0)?`<rect x="${x+36+s*w}" y="${yy+40+l*24}" width="${Math.max(1.5,w-1)}" height="12" style="fill:var(--clk)${mu>>l&1?';opacity:.25':''}"/>`:'').join('')).join('')}</g>`;
  for(let l=0;l<8;l++)h+=port('q'+l,x+NW,yy+46+l*24,'out','trig',esc(padName(l)).slice(0,10),{trig:54+l});
  for(let l=0;l<8;l++)h+=port('qm'+(l+1),x,yy+46+l*24,'in','tin','M',{key:'drum.mute'+(l+1)});
  h+=port('qnext',x,yy+242,'in','tin','next pattern',{key:'drum.next'})+port('qprev',x,yy+266,'in','tin','previous pattern',{key:'drum.prev'});}
 if(smpShown()){used++;const {x,y:yy}=nodePos('p0'),c=cssv('--pitch');
  h+=`<g class="blk mblk" data-n="p0"><rect class="b" x="${x}" y="${yy}" width="${NW}" height="${nodeH('p0')}"/><rect x="${x}" y="${yy}" width="${NW}" height="3" fill="${c}"/><text x="${x+16}" y="${yy+24}" style="font-weight:800">SAMPLES</text></g>`;
  N8.filter(i=>!isPly(i)).forEach((i,n)=>h+=port('p'+i,x,yy+46+n*24,'in','padin',`${i+1}  ${esc(V[`pad${i+1}.file`]||'(empty)')}`,{pad:i}));
  h+=port('ps',x+NW,yy+26,'out','pitch','out',{voct:4});}
 if(+V['dist.on']){used++;const {x,y:yy}=nodePos('x0');h+=`<g class="blk mblk" data-n="x0"><rect class="b" x="${x}" y="${yy}" width="${NW}" height="${nodeH('x0')}"/><rect x="${x}" y="${yy}" width="${NW}" height="3" fill="${cssv('--pitch')}"/><text x="${x+56}" y="${yy+24}" style="font-weight:800">DISTORTION</text><text x="${x+56}" y="${yy+74}" class="small" style="fill:var(--dim)">drive ${Math.round(V['dist.drive']*100)} %, mix ${Math.round(V['dist.mix']*100)} %</text></g>`
   +fsel(x+54,yy+44,90,'type','dist.type',opts(C['dist.type'],0,+V['dist.type']))+port('xi',x,yy+22,'in','distin','in')+port('xd',x,yy+70,'in','dmod','drive')+port('xo',x+NW,yy+22,'out','pitch','out',{voct:4,dist:1});}
 for(const [id,on,t] of [['c0',ccShown(),'MIDI CC'],['k0',keyShown(),'MIDI KEYS']]){if(!on)continue;used++;const {x,y:yy}=nodePos(id);
  h+=`<g class="blk mblk" data-n="${id}"><rect class="b" x="${x}" y="${yy}" width="${NW}" height="${nodeH(id)}"/><rect x="${x}" y="${yy}" width="${NW}" height="3" fill="${cssv('--gate')}"/><text x="${x+16}" y="${yy+24}" style="font-weight:800">${t}</text></g>`;
  if(id=='c0')CCS.forEach((src,k)=>h+=lsel(x+90,yy+48+k*24,150,'which CC','midi.cc'+(k+5),'cc')+port('cx'+k,x+NW,yy+48+k*24,'out','mod','',{src}));
  else{KEYT.forEach((t,k)=>h+=(k<4?lsel(x+130,yy+48+k*24,110,'which key','midi.note'+(k+1),'note'):lsel(x+130,yy+48+k*24,110,'which program','midi.pc'+(k-3),'pc'))+port('kt'+k,x+NW,yy+48+k*24,'out','trig','',{trig:t})+`<text x="${x+16}" y="${yy+52+k*24}" class="small" style="fill:var(--dim)">${k<4?'key':'program change'}</text>`);
   h+=`<text x="${x+16}" y="${yy+196}" class="small" style="fill:var(--dim)">program loads patch</text>`+fsel(x+170,yy+192,70,'program n loads patch n','midi.pcload',opts(['no','yes'],0,+V['midi.pcload']));}}
 for(const i of plys()){used++;const {x,y:yy}=nodePos('u'+i),k='pad'+(i+1)+'.',st=+V[k+'semis'],l=+V[k+'stretch'],d=+V[k+'decay'],dr=+V[k+'drive'];
  h+=`<g class="blk mblk" data-n="u${i}"><rect class="b" x="${x}" y="${yy}" width="${NW}" height="${nodeH('u')}"/><rect x="${x}" y="${yy}" width="${NW}" height="3" fill="${cssv('--pitch')}"/>
   <text x="${x+70}" y="${yy+24}" style="font-weight:800">${esc((V[k+'file']||'SAMPLE PLAYER').slice(0,16))}</text>${[V[k+'file']?`sample player ${i+1}`:'click to choose a sample',`pitch ${st>0?'+':''}${st} st, length ${Math.round(l*100)} %`,`decay ${d>=3990?'whole':fMs(d)}`,`drive ${Math.round(dr*100)} %`].map((t,n)=>`<text x="${x+70}" y="${yy+46+n*22}" class="small" style="fill:var(--dim)">${t}</text>`).join('')}</g>`;
  h+=port('u'+i+'t',x,yy+22,'in','padin','trig',{pad:i});PIN.forEach((_,q)=>h+=port('u'+i+'i'+q,x,yy+46+q*24,'in','umod',PINL[q],{pad:i,q}));h+=port('u'+i+'o',x+NW,yy+22,'out','pitch','out',{voct:4,ply:i+1});}
 for(const i of M16){const m=val(i,'mode');if(!m)continue;used++;const {x:X1,y:yy}=nodePos('m'+i),W1=NW;
  h+=`<g class="blk mblk" data-n="m${i}"><rect class="b" x="${X1}" y="${yy}" width="${W1}" height="${nodeH('m'+i)}"/><rect x="${X1}" y="${yy}" width="${W1}" height="3" fill="${MHEX[m]}"/>
   <text x="${X1+56}" y="${yy+24}" style="font-weight:800">${mName(i).toUpperCase()}${+V[K(i,'cycle')]&&m==M.ENV?'<tspan class="small" style="font-weight:400;fill:var(--dim)"> cycle</tspan>':''}</text>
   <text x="${X1+56}" y="${yy+44}" class="small" style="fill:var(--dim)">${m==M.ENV?`A${Math.round(val(i,'attack_ms'))} D${Math.round(val(i,'decay_ms'))} S${Math.round(val(i,'sustain')*100)}% R${Math.round(val(i,'release_ms'))}`:m==M.LOGIC||blockSel(m)?'':modSummary(i)}</text>${modIcon(i,X1+96,yy+54,110,30)}${m==M.LOGIC?`<foreignObject x="${X1+54}" y="${yy+31}" width="116" height="28"><select class="lsel" title="which logic" style="width:112px;padding:1px 4px;font-size:12px" onchange="setv('${K(i,'op')}',this.value).then(render)">${opts(LOPS,0,val(i,'op'))}</select></foreignObject><text x="${X1+56}" y="${yy+76}" class="small" style="fill:var(--dim)">${logicText(i)}</text>`:''}</g>`;
  if(m==M.LOGIC){h+=logicPorts(i,X1,yy);continue;}
  h+=modPorts(i,m,X1,yy);
  if(i==drumMod())['kick','snare','closed','open'].forEach((l,k)=>{const x=X1+46+k*58;h+=`<text x="${x}" y="${yy+103}" text-anchor="middle" class="small">${l}</text>`+port('d'+k,x,yy+114,'out','trig','',{trig:50+k,down:1});});}
 if(!used)h+=`<text x="${(WS.x0+WS.x1)/2}" y="${(WS.y0+WS.y1)/2}" text-anchor="middle" style="fill:var(--dim)">Empty patch. Start with a template, or drag a module from the bar above</text>`;
 // ---- the panel: bottom rows (CV jacks, V/oct, audio in)
 const yb=H-230;
 for(let i=0;i<8;i++){const x=COLX(i);h+=`<g class="blk"><circle cx="${x}" cy="${yb+60}" r="11" style="fill:var(--jack);stroke:var(--ring)" stroke-width="4"/><circle id="jl${i}" cx="${x}" cy="${yb+34}" r="5" style="fill:var(--raise2)"/>
  <text x="${x}" y="${yb+92}" text-anchor="middle" style="font-size:11px">CV${i+1}</text><text x="${x}" y="${yb+106}" text-anchor="middle" style="font-size:10px;fill:var(--dim)">${BIP[i]?'±5V':'0-10V'}</text></g>`;
  PORTS['j'+i]={id:'j'+i,x,y:yb+14,dir:'in',kind:'jack'};h+=`<circle cx="${x}" cy="${yb+14}" r="5" style="fill:var(--panel2);stroke:var(--ring)"/>`;}
 [['va','V/OCT A',voctCol(0),0],['vb','V/OCT B',voctCol(1),1]].forEach(([id,l,c,o])=>{const x=COLX(c);h+=`<circle cx="${x}" cy="${yb+160}" r="11" style="fill:var(--jack);stroke:var(--ring)" stroke-width="4"/><text x="${x}" y="${yb+194}" text-anchor="middle" style="font-size:11px">${l}</text>`;
  h+=port(id,x,yb+132,'in','vin','',{voct:o});});
 h+=`<text x="${COLX(3)}" y="${yb+194}" text-anchor="middle" style="font-size:11px;fill:var(--dim)">MIDI IN (left)</text>`;
 [['alg','L',6,32,22],['arg','R',7,33,23]].forEach(([id,l,c,tr,sr])=>{const x=COLX(c);h+=`<circle cx="${x}" cy="${yb+160}" r="11" style="fill:var(--jack);stroke:var(--ring)" stroke-width="4"/><text x="${x}" y="${yb+194}" text-anchor="middle" style="font-size:11px">IN ${l}</text>`;
  h+=port(id,x,yb+132,'out','trig','',{trig:tr,src:sr});});
 // ---- cables
 let cab='';CABS=[];
 const JP=['o','n','e','c'];  // a jack plays one of these four module outputs
 for(let j=0;j<8;j++){const m=onJ(j),jo=+V[K(j,'jackout')];if(+V[K(j,'jackkind')]||m<0||!val(m,'mode'))continue;
  cab+=cable(JP[jo]+m,'j'+j,jo>=2?CT:MHEX[val(m,'mode')],'',`jack:${j}`);}
 const trigPort=t=>Object.values(PORTS).find(p=>p.trig===t);  // 42..49 = a module's own output: a trigger while it is above 1 V
 const srcPort=x=>x==1?'mcc':x>=2&&x<=9?'o'+(x-2):x==10?'mmw':x==11||x==12?'mv1':x==13?'mpb':x>=14&&x<=21?'o'+(x-14):x==22?'alg':x==23?'arg':x>=24&&x<=31?'bt'+(x-24):x>=32&&x<=39?'g'+(x-32):x==40||x==41?`s${x-39}p`:x==42||x==43?`m${x-41}p`:x==44||x==45?'mv1':x==46||x==47?`m${x-43}p`:x>=48&&x<=51?'cc'+(x-48):x>=52&&x<=59?'cx'+(x-52):x>=60?'o'+(x-52):null;
 for(let j=0;j<8;j++){const k=val(j,'jackkind'),x=val(j,'jacksrc');if(!k||k==4)continue;const a=k==1?(trigPort(x)||{}).id:k==2?srcPort(x):x&1?'vb':'va';if(a)cab+=cable(a,'j'+j,k==1?CT:k==2&&(x<40||x>47)?CM:CP,'',`jack:${j}`);}
 const padPort=i=>isPly(i)?'u'+i+'t':'p'+i;
 if(+V['drum.on']&&+V['drum.pads'])for(let i=0;i<8;i++)if(V[`pad${i+1}.file`]&&lane(i,playPat()))cab+=cable('q'+i,padPort(i),cssv('--ring'),'fixed','');  // built in, see "plays the sample pads"
 for(let i=0;i<8;i++){const src=(isPly(i)||V[`pad${i+1}.file`])&&trigPort(+V[`pad${i+1}.trig`]);if(src)cab+=cable(src.id,padPort(i),CT,'',`pad:${i}`);}
 for(const i of M16){const r=val(i,'retrig');if(!r||!val(i,'mode'))continue;const src=trigPort(r-1);if(src)cab+=cable(src.id,'r'+i,CT,'',`retrig:${i}`);}
 for(const i of M16){const m=val(i,'mode');if(!usesTrig(m))continue;const src=trigPort(val(i,'gate'));if(src)cab+=cable(src.id,'t'+i,CT,'',`trig:${i}`);
  if(m==M.LOGIC&&val(i,'op')<=4){const b=trigPort(val(i,'inb'));if(b)cab+=cable(b.id,'b'+i,CT,'',`inb:${i}`);}}
 TIN.forEach((t,k)=>{const src=PORTS[t.id]&&+V[t.k]!=NOTRIG&&trigPort(+V[t.k]);if(src)cab+=cable(src.id,t.id,CT,'',`tin:${k}`);});
 const dPort=d=>d==2?'j'+smpCv():d?'vb':'va';
 for(const i of plys()){PIN.forEach((_,q)=>{const s=pinV(i,q)&&srcPort(pinV(i,q));if(s)cab+=cable(s,`u${i}i${q}`,CM,'',`um:${i*4+q}`);});[0,1,2].forEach(j=>{if(plyOn(i,j))cab+=cable(`u${i}o`,dPort(j),CP,'',`uout:${i*4+j}`);});if(inDist(i))cab+=cable(`u${i}o`,'xi',CP,'',`din:${i}`);}
 if(+V['dist.on']){[0,1,2].forEach(d=>{if(distOn(d))cab+=cable('xo',dPort(d),CP,'',`dout:${d}`);});if(N8.some(i=>!isPly(i)&&inDist(i)))cab+=cable('ps','xi',CP,'','din:8');const s=+V['dist.drive_in']&&srcPort(+V['dist.drive_in']);if(s)cab+=cable(s,'xd',CM,'','dmod:0');}
 [0,1,2].forEach(d=>{if(dOn(d)&&N8.some(i=>!isPly(i)&&plyOn(i,d)))cab+=cable('ps',dPort(d),CP,'',d==2?`jack:${smpCv()}`:`voct:${d}`);});
 for(const x of mods()){const s=srcPort(x.src);if(s)cab+=cable(s,(val(x.to,'mode')==M.WOB&&x.param==1?'d':'i')+x.to,x.src>39&&x.src<48?CP:CM,'',`mod:${x.n}`);}
 [0,1].forEach(o=>{const f=+V[o?'voct.b':'voct.a'],src=f==4?0:f>8?PORTS['o'+(f-9)]:vSeq(o)?PORTS['s'+vSeq(o)+'p']:Object.values(PORTS).find(p=>p.kind=='pitch'&&p.voct==f&&!p.ply);if(src)cab+=cable(src.id,o?'vb':'va',CP,'',`voct:${o}`);});
 [['gck','gatein.clock'],['grs','gatein.reset'],['grn','gatein.run']].forEach(([id,k])=>{if(+V[k])cab+=cable('g'+(+V[k]-1),id,CT,'',`${k}:0`);});
 for(const j of joinList()){const src=trigPort(j.src),to=jPort(j.to);if(src&&PORTS[to])cab+=cable(src.id,to,CT,'',`join:${j.s}`);}
 sv.setAttribute('viewBox',`0 0 ${PW} ${H}`);
 sv.innerHTML=h.replace('<!--cabs-->',()=>`<g id="cabs">${cab}</g>`)+`<g id="cabtop" style="pointer-events:none"></g><path id="tmp" class="cable" style="stroke:var(--txt);pointer-events:none" d=""/>`;ownPorts();if(TIDY){TIDY=false;const p=tidyPlan();if(Object.keys(p).length){AP=p;return drawPatch();}}if(FOC)focus(FOC);}
// Everything patched into an S&H is its signal, except cables that move its range or level
const shIn=(x,i)=>x.to==i&&x.param!=1&&x.param!=9;
// An S&H that loses its signal makes random voltages again (its range was 0, so it would stay silent)
// What a new cable starts with: a signal goes in 1:1, the depth of a wobble gets 25 cents
const pdef=(i,p)=>{const m=val(i,'mode');return p==2&&[M.SH,M.QUANT,M.WOB].includes(m)?5:m==M.WOB&&p==1?.02:PDEF[p];};
const ownIn=m=>m==M.SH?[[2,'signal to hold'],[1,'range'],[9,'level']]:m==M.QUANT?[[2,'signal to quantize'],[9,'level']]:m==M.WOB?[[2,'signal that wobbles'],[1,'depth'],[0,'speed'],[9,'level']]:0;
function shFree(i,o){if(val(i,'mode')==M.SH&&!val(i,'depth'))o[K(i,'depth')]=2.5;}
// v3.36.1: a logic module looks like the gate it is: inputs A and B, one out, and its type on the block
const LOPS=['AND','OR','XOR','NAND','NOR','NOT','Flip-flop','Chance','Chance, the rest','Compare'];  // = rhythm::OP_NAMES
const logicB=i=>val(i,'op')<=4,logicA=i=>val(i,'op')!=9;  // which inputs this type uses
const logicText=i=>{const o=val(i,'op'),p=Math.round(val(i,'chance')*100);return o==7?`lets ${p}% of A through`:o==8?`lets ${100-p}% of A through`:o==9?`on when ${mName(val(i,'inb')%16)} > ${val(i,'cmp_level').toFixed(1)} V`
 :['on when A and B are both on','on when A or B is on','on when only one of them is on','off only when both are on','on when both are off','on when A is off','each A switches it on or off'][o]||'';};
const trigUsed=t=>trigUsers(t).length+padUsers(t).length+tinUsers(t).length>0;
// The ports of a logic block. The other outputs and "mod" only show when an older patch uses them.
function logicPorts(i,x,y){const jo=k=>N8.some(j=>!val(j,'jackkind')&&onJ(j)==i&&val(j,'jackout')==k);
 let h=(logicA(i)?port('t'+i,x,y+26,'in','trigin','A',{mod:i}):'')+(logicB(i)?port('b'+i,x,y+56,'in','trigin','B',{mod:i,isB:1}):'')
  +port('o'+i,x+NW,y+41,'out','mod','out',{src:sOut(i),from:i,jo:0,trig:tHigh(i)});
 if(mods().some(c=>c.to==i))h+=port('i'+i,x,y+80,'in','modin','mod',{mod:i});
 if(jo(1))h+=port('n'+i,x+NW,y+16,'out','sig','inv',{from:i,jo:1});
 if(jo(2)||trigUsed(tEor(i)))h+=port('e'+i,x+NW,y+62,'out','trig','EOR',{trig:tEor(i),from:i,jo:2});
 if(jo(3)||trigUsed(tEoc(i)))h+=port('c'+i,x+NW,y+80,'out','trig','EOC',{trig:tEoc(i),from:i,jo:3});
 return h;}
// v3.38: which modules have their main choice as a menu on the block
const blockSel=m=>m==M.CLK||m==M.NOISE||m==M.QUANT||m==M.WOB||m==M.MPIT;
// The ports of every other module: only the inputs it does something with, and one output. When it can
// give more than one signal, a menu next to the output chooses which. The separate inv / EOR / EOC
// outputs of before are only drawn while a patch still uses them.
const MODIN={[M.LFO]:'rate',[M.LFOG]:'rate',[M.ENV]:'decay',[M.FIX]:'add',[M.SH]:'in',[M.QUANT]:'in',[M.WOB]:'in',[M.EUC]:'level',[M.DRUM]:'level',[M.GATE]:'level',[M.VEL]:'level'};
function modPorts(i,m,x,y){const jo=k=>N8.some(j=>!val(j,'jackkind')&&onJ(j)==i&&val(j,'jackout')==k),many=outMask(m)>1,X=x+NW;let h='';
 if(usesTrig(m)&&m!=M.MPIT)h+=port('t'+i,x,y+22,'in','trigin','trig',{mod:i});
 if(m==M.ENV||m==M.LFO||m==M.LFOG)h+=port('r'+i,x,y+46,'in','retrigin','retrig',{mod:i});
 if(MODIN[m]||mods().some(c=>c.to==i))h+=port('i'+i,x,y+70,'in','modin',MODIN[m]||'level',{mod:i});
 if(m==M.WOB)h+=port('d'+i,x,y+46,'in','modin','depth',{mod:i,par:1});
 h+=port('o'+i,X,y+70,'out','mod',many?'':'out',{src:sOut(i),from:i,jo:0,trig:tHigh(i)});
 if(many)h+=fsel(X-98,y+70,84,'what this output gives',K(i,'output'),outOpts(i));
 if(jo(1))h+=port('n'+i,X,y+16,'out','sig','inv',{from:i,jo:1});
 if(jo(2)||trigUsed(tEor(i)))h+=port('e'+i,X,y+32,'out','trig','EOR',{trig:tEor(i),from:i,jo:2});
 if(jo(3)||trigUsed(tEoc(i)))h+=port('c'+i,X,y+48,'out','trig','EOC',{trig:tEoc(i),from:i,jo:3});
 if(m==M.CLK)h+=fsel(x+54,y+44,100,'how often',K(i,'div'),opts(C['out.div'],0,val(i,'div')));
 if(m==M.NOISE)h+=fsel(x+54,y+44,100,'colour of the noise',K(i,'noise'),opts(C['out.noise'],0,val(i,'noise')));
 if(m==M.WOB)h+=fsel(x+54,y+44,100,'type',K(i,'wobble'),opts(C['out.wobble'],0,val(i,'wobble')));
 if(m==M.QUANT)h+=fsel(x+54,y+44,132,'scale',K(i,'qscale'),qScales(i))+(val(i,'qscale')?fsel(x+192,y+44,52,'key',K(i,'qkey'),opts(KEYS,0,val(i,'qkey'))):'');
 if(m==M.MPIT)h+=fsel(x+54,y+44,120,'which MIDI voice',K(i,'gate'),VTR.map((t,k)=>`<option value="${t}"${t==val(i,'gate')?' selected':''}>voice ${k+1}</option>`).join(''));
 return h;}
function modSummary(i){const m=val(i,'mode');
 if(m==M.LFO||m==M.LFOG)return (+V[K(i,'sync')]?C['out.div'][val(i,'div')]:fHz(val(i,'rate')))+'  ±'+val(i,'depth').toFixed(1)+' V';
 if(m==M.ENV)return `A ${fMs(val(i,'attack_ms'))}  D ${fMs(val(i,'decay_ms'))}  S ${Math.round(val(i,'sustain')*100)}%  R ${fMs(val(i,'release_ms'))}`;
 if(m==M.FIX)return fV(val(i,'fixed'));if(m==M.CLK)return 'every '+C['out.div'][val(i,'div')];
 if(m==M.EUC)return `${val(i,'hits')} in ${val(i,'steps')}`+(val(i,'rotate')?` rot ${val(i,'rotate')}`:'');
 if(m==M.DRUM)return `${C['out.voice'][val(i,'voice')]}  fill ${Math.round(val(i,'fill')*100)}%`;
 if(m==M.SH){const c=mods().find(x=>shIn(x,i));return c?'holds '+srcName(c)+(val(i,'depth')?' + random':''):'random ±'+val(i,'depth').toFixed(1)+' V';}
 if(m==M.LOGIC)return logicText(i);if(m==M.MPIT)return 'MIDI voice '+(Math.max(0,VTR.indexOf(val(i,'gate')))+1)+', 1 V/oct';if(m==M.QUANT)return 'notes of '+(val(i,'qscale')?KEYS[val(i,'qkey')]+' '+Object.keys(SCALES)[val(i,'qscale')-1]:'the patch\'s scale');if(m==M.WOB)return fWob(val(i,'depth'))+', '+fHz(val(i,'rate'));if(m==M.NOISE)return C['out.noise'][val(i,'noise')]+' ±'+val(i,'depth').toFixed(1)+' V';return MODE_HELP[m]||'';}
function modIcon(i,x,y,w,h){const m=val(i,'mode');let d='';if(m==M.LFO||m==M.LFOG)d=shapePath(val(i,'shape'),w,h,3);else if(m==M.ENV)d=envPath(i,w,h).d;else return '';
 return `<path transform="translate(${x-40},${y})" d="${d}" stroke="${MHEX[m]}" stroke-width="2" fill="none" opacity=".8"/>`;}
function cable(a,b,col,cls,tag){const p=PORTS[a],q=PORTS[b];if(!p||!q)return '';CABS.push([a,b]);
 // panel jacks (top row / bottom row) leave and arrive vertically, block ports sideways
 const vOut=p.down||p.y<190||p.y>890,vIn=q.kind=='jack'||q.kind=='vin',dx=Math.min(150,Math.max(q.kind=='gin'?14:44,Math.abs(q.x-p.x)*.45)),dy=Math.max(50,Math.abs(q.y-p.y)*.45);
 const c1=vOut?`${p.x} ${p.y+(q.y>p.y?dy:-dy)}`:`${p.x+dx} ${p.y+20}`,c2=vIn?`${q.x} ${q.y-dy}`:`${q.x-dx} ${q.y+20}`;
 const d=`M${p.x} ${p.y}C${c1} ${c2} ${q.x} ${q.y}`;
 return `<path class="cable ${cls}${tag&&tag==SEL?' sel':''}" stroke="${col}" d="${d}" data-a="${a}" data-b="${b}" ${tag?`data-c="${tag}"`:''}/>`;}
// ---- v3.57 less of a mess: focus and tidy up
// Point at a block, a dot or a cable, and only the cables that belong to it stay bright.
let CABS=[],FOC='';
const blockIds=()=>[...document.querySelectorAll('#pv .mblk')].map(e=>e.dataset.n);
function ownPorts(){const l=blockIds().map(k=>({k,...nodePos(k),h:nodeH(k)}));  // a dot belongs to the block it lies on, or it is a jack of the panel
 for(const p of Object.values(PORTS)){const b=l.findLast(b=>p.x>=b.x-1&&p.x<=b.x+NW+1&&p.y>=b.y&&p.y<=b.y+b.h+30);p.own=p.y<WS.y0-8||p.y>WS.y1+8||!b?p.id:b.k;}}
function focus(f){FOC=f;const sv=$('pv');sv.classList.toggle('foc',!!f);
 sv.querySelectorAll('#cabs .cable').forEach(e=>{const a=PORTS[e.dataset.a],b=PORTS[e.dataset.b];e.classList.toggle('on',!!f&&(f=='c:'+e.dataset.c||f=='p:'+e.dataset.a||f=='p:'+e.dataset.b||a&&f=='b:'+a.own||b&&f=='b:'+b.own));});
 $('cabtop').innerHTML=[...sv.querySelectorAll('#cabs .on')].map(e=>e.outerHTML).join('');}  // those also run over the blocks, so you can follow them
function focusOf(t){const c=t.closest('.cable'),p=t.closest('.port'),b=t.closest('.mblk');if(c&&c.dataset.c)return 'c:'+c.dataset.c;
 if(p&&CABS.some(x=>x[0]==p.dataset.p||x[1]==p.dataset.p))return 'p:'+p.dataset.p;const k=b?b.dataset.n:p&&PORTS[p.dataset.p]&&blockIds().includes(PORTS[p.dataset.p].own)?PORTS[p.dataset.p].own:0;return k?'b:'+k:'';}
// Tidy up: the blocks go in columns. It starts with any order and keeps trying small changes (move a block, swap two).
// A change that makes the cables shorter and gives fewer crossings stays; in the beginning a slightly worse one may
// stay too, or it would get stuck early ("simulated annealing"). Its dice always roll the same, so the result is the same.
function tidyPlan(){ownPorts();const ids=blockIds(),n=ids.length;if(!n)return {};
 const H=ids.map(nodeH),at=ids.map(nodePos),ix=Object.fromEntries(ids.map((k,i)=>[k,i])),W=WS.x1-WS.x0,HH=WS.y1-WS.y0-10,cols=Math.max(1,Math.floor((W-20)/(NW+64)));
 const end=p=>{const i=ix[p.own];return i===undefined?{x:p.x,y:p.y}:{i,x:p.x-at[i].x,y:p.y-at[i].y,r:p.dir=='out'&&!p.down};};
 const E=CABS.map(c=>[end(PORTS[c[0]]),end(PORTS[c[1]])]).filter(e=>e[0].i!==undefined||e[1].i!==undefined);
 const step=(W-40-NW)/Math.max(1,cols-1),X=Array.from({length:cols},(_,c)=>WS.x0+20+(cols>1?c*step:0));let seed=7;const rnd=()=>(seed=seed*16807%2147483647)/2147483647,ri=k=>Math.floor(rnd()*k);
 const side=(e,o)=>(e[0].i==o||e[1].i==o);
 function lay(S){const P=[];for(let c=0;c<cols;c++){const l=S.c[c],sum=l.reduce((a,i)=>a+H[i],0),free=HH-sum,gap=Math.min(46,Math.max(8,free/(l.length+1)));let y=WS.y0+6+Math.max(0,free-gap*(l.length-1))*S.o[c];for(const i of l){P[i]={x:X[c],y};y+=H[i]+gap;}if(sum+8*(l.length-1)>HH)P.bad=(P.bad||0)+sum-HH+99;}return P;}
 const cut=(a,b,c,d)=>{const s=(p,q,r)=>(q.x-p.x)*(r.y-p.y)-(q.y-p.y)*(r.x-p.x);return s(a,b,c)*s(a,b,d)<0&&s(c,d,a)*s(c,d,b)<0;};
 function cost(S){const P=lay(S);let k=(P.bad||0)*1e4;const L=E.map(([a,b])=>{const f=(e)=>e.i===undefined?e:{x:P[e.i].x+e.x,y:P[e.i].y+e.y};return [f(a),f(b),a,b];});
  L.forEach(([p,q,a,b],i)=>{k+=Math.hypot(p.x-q.x,(p.y-q.y)*.8);if(a.r){const need=b.i!==undefined&&q.x<p.x+30;if(need)k+=500+(p.x-q.x)*.6;}
   for(let j=0;j<i;j++)if(cut(p,q,L[j][0],L[j][1]))k+=110;
   for(let t=1;t<8;t++){const x=p.x+(q.x-p.x)*t/8,y=p.y+(q.y-p.y)*t/8;for(let o=0;o<n;o++)if(o!=a.i&&o!=b.i&&x>P[o].x-6&&x<P[o].x+NW+6&&y>P[o].y-6&&y<P[o].y+H[o]+6)k+=80;}});return k;}
 const S={c:Array.from({length:cols},()=>[]),o:Array(cols).fill(.4)};ids.forEach((_,i)=>S.c[S.c.reduce((b,l,c)=>l.reduce((a,x)=>a+H[x]+20,0)<S.c[b].reduce((a,x)=>a+H[x]+20,0)?c:b,0)].push(i));
 const copy=s=>({c:s.c.map(l=>[...l]),o:[...s.o]});let cur=S,k=cost(S),best=S,bk=k;const N=Math.min(30000,4000+n*2200),t0=performance.now();
 for(let i=0;i<N;i++){if(!(i&255)&&performance.now()-t0>900)break;const T=260*Math.pow(1-i/N,2)+1,s=copy(cur),r=rnd();
  if(r<.2)s.o[ri(cols)]=rnd();else{const c=ri(cols);if(!s.c[c].length)continue;const a=ri(s.c[c].length),d=ri(cols);
   if(r<.6){const [b]=s.c[c].splice(a,1);s.c[d].splice(ri(s.c[d].length+1),0,b);}else{if(!s.c[d].length)continue;const b=ri(s.c[d].length),t=s.c[c][a];s.c[c][a]=s.c[d][b];s.c[d][b]=t;}}
  const q=cost(s);if(q<k||rnd()<Math.exp((k-q)/T)){cur=s;k=q;if(q<bk){best=s;bk=q;}}}
 const P=lay(best),o={};if(P.bad)return {};ids.forEach((id,i)=>o[id]={x:Math.round(P[i].x),y:Math.round(P[i].y)});return o;}
function tidy(){const p=tidyPlan();if(!Object.keys(p).length)return toast('There is nothing to tidy, or not enough room');Object.assign(NPOS,p);keepPos();drawPatch();toast('Tidied up. Undo puts it back');}
// Every patch remembers its own layout in this browser
function posStore(){const t=JSON.stringify(NPOS);localStorage.setItem('npos',t);localStorage.setItem('nposOf',P.name||'');if(P.name)localStorage.setItem('npos:'+P.name,t);}
function posLoad(){const n=P.name||'';if((localStorage.nposOf??n)!=n){NPOS=JSON.parse(localStorage.getItem('npos:'+n)||'{}');AP={};}localStorage.setItem('npos',JSON.stringify(NPOS));localStorage.setItem('nposOf',n);}
function svgPt(ev){const sv=$('pv'),pt=sv.createSVGPoint();pt.x=ev.clientX;pt.y=ev.clientY;return pt.matrixTransform(sv.getScreenCTM().inverse());}
const fits=(s,t)=>(s.trig!==undefined&&(t.kind=='padin'||t.kind=='tin'||((t.kind=='trigin'||t.kind=='retrigin')&&(s.kind=='trig'||s.from!==t.mod))))||(s.kind=='trig'&&t.kind=='modin'&&s.src!==undefined&&s.from!==t.mod)||(t.kind=='gin'&&s.gate!==undefined)||(s.kind=='pitch'&&s.voct!==undefined&&t.kind=='vin')||(s.seq&&s.kind=='pitch'&&t.kind=='vin')||(s.src>1&&t.kind=='umod')||(s.kind=='pitch'&&s.src&&t.kind=='modin')||(s.kind=='mod'&&t.kind=='modin'&&s.from!==t.mod)||
 (s.from!==undefined&&s.jo===0&&t.kind=='vin')||(t.kind=='jack'&&(s.from!==undefined||s.trig!==undefined||s.src>1||s.voct==4))||(t.kind=='distin'&&s.voct==4&&!s.dist)||(t.kind=='dmod'&&s.src>1);  // any output can play any CV jack
let NDRAG=null;  // a module being moved: {i, dx, dy, moved}
function initPatch(){const sv=$('pv');drawPalette();
 sv.addEventListener('dragover',ev=>ev.preventDefault());
 sv.addEventListener('drop',ev=>{ev.preventDefault();const d=ev.dataTransfer.getData('text/plain'),q=svgPt(ev);palAdd(d,q.x,q.y);});
 sv.addEventListener('pointerdown',ev=>{if(ev.target.closest('select'))return;const q=svgPt(ev);let p=null,bd=14;  // the nearest output port (a cable may lie on top of it)
  for(const t of Object.values(PORTS)){if(t.dir!='out')continue;const d=Math.hypot(t.x-q.x,t.y-q.y);if(d<bd){bd=d;p=t;}}
  if(!p){const g=ev.target.closest('.mblk');if(!g)return;const i=g.dataset.n,pos=nodePos(i);
   NDRAG={i,dx:q.x-pos.x,dy:q.y-pos.y,moved:false,x0:q.x,y0:q.y};sv.setPointerCapture(ev.pointerId);ev.preventDefault();return;}
  ev.preventDefault();ev.stopPropagation();DRAG=p;sv.setPointerCapture(ev.pointerId);
  sv.querySelectorAll('.port').forEach(e=>{const t=PORTS[e.dataset.p];e.classList.toggle('ok',!!t&&t.dir=='in'&&fits(p,t));});});
 sv.addEventListener('pointermove',ev=>{if(NDRAG){const q=svgPt(ev);if(Math.hypot(q.x-NDRAG.x0,q.y-NDRAG.y0)>4)NDRAG.moved=true;if(!NDRAG.moved)return;
   NPOS[NDRAG.i]={x:Math.max(WS.x0,Math.min(WS.x1-NW-20,q.x-NDRAG.dx)),y:Math.max(WS.y0,Math.min(WS.y1-nodeH(NDRAG.i),q.y-NDRAG.dy))};drawPatch();return;}
  if(!DRAG)return;const q=svgPt(ev),p=DRAG,dx=Math.max(40,Math.abs(q.x-p.x)*.45);
  $('tmp').setAttribute('d',`M${p.x} ${p.y}C${p.x+dx} ${p.y+30} ${q.x-dx} ${q.y+30} ${q.x} ${q.y}`);
  $('tmp').setAttribute('stroke',p.kind=='trig'?CT:p.kind=='pitch'?CP:CM);});
 sv.addEventListener('pointerup',ev=>{if(NDRAG){const n=NDRAG;NDRAG=null;if(n.moved){Object.assign(NPOS,{...AP,...NPOS});keepPos();dragEnd=Date.now();}else if(FXB[n.i])fxPop(ev,n.i);else if(n.i=='x0')distPop(ev);else if(n.i=='c0'||n.i=='k0')midiPop(ev,n.i);else if(n.i[0]=='p')toSmp();else if(n.i[0]=='u')plyPop(ev,+n.i.slice(1));else if(n.i[0]=='q')openSeq(4);else if(n.i[0]=='s')seqPop(ev,+n.i[1]);else modPop(ev,+n.i.slice(1));return;}
  if(!DRAG)return;const s=DRAG;DRAG=null;$('tmp').setAttribute('d','');sv.querySelectorAll('.port.ok').forEach(e=>e.classList.remove('ok'));
  const q=svgPt(ev);let best=null,bd=22;for(const t of Object.values(PORTS)){if(t.dir!='in'||!fits(s,t))continue;const d=Math.hypot(t.x-q.x,t.y-q.y);if(d<bd){bd=d;best=t;}}
  dragEnd=Date.now();if(best)connect(s,best,ev);});
 sv.addEventListener('pointerover',ev=>{if(!DRAG&&!NDRAG&&ev.pointerType!='touch'){const f=focusOf(ev.target);if(f!=FOC)focus(f);}});sv.addEventListener('pointerleave',()=>focus(''));
 sv.addEventListener('click',ev=>{const c=ev.target.closest('.cable');if(!c||!c.dataset.c)return;ev.stopPropagation();SEL=c.dataset.c;
  const [t,n]=SEL.split(':');if(t=='mod')cablePop(ev,+n);else cableInfo(ev,t,+n);drawPatch();});}
// v3.35 the pitch of a MIDI voice dragged to a CV jack: through a MIDI pitch module, a new one if that voice has none
async function voiceToJack(n,j){const t=VTR[n-1];let i=M16.find(k=>val(k,'mode')==M.MPIT&&val(k,'gate')==t);const o={};
 if(i===undefined){i=[j,3,2,7,6,11,10,15,14,5,4,1,0,13,12,9,8].find(k=>!val(k,'mode'));if(i===undefined)return toast(FULL);
  o[K(i,'mode')]=M.MPIT;o[K(i,'gate')]=t;if(i!=j&&onJ(i)==i)o[K(i,'jack')]=8;}
 Object.assign(o,plugJack(j,i));await setMany(o);toast(`CV ${j+1} plays the pitch of MIDI voice ${n}`+(BIP[j]?'':': this jack is 0-10 V, so notes below its 0 V note stay at 0 V'));render();}
async function connect(s,t,ev){
 if(s.seq==2&&!+V['seq2.on']&&!+V['seq.source'])await setv('seq2.on',1);  // using sequencer 2 turns it on (with a song, voice 2 of the song)
 if(t.kind=='gin')return plugTrig(t.key,s.gate,t.id,`Gate ${s.gate+1}: ${t.key=='gatein.clock'?'every pulse moves the clock on':t.key=='gatein.reset'?'back to step 1':'the clock runs while it is high'}`);
 if(t.kind=='umod'){const p=`pad${t.pad+1}.`,n=PIN[t.q],o={[p+n+'_in']:s.src};
  if(t.q==0)o[p+'pitch_amt']=s.src>=40&&s.src<48&&s.src!=44&&s.src!=45||(s.src>13&&sMod(s.src)>=0&&val(sMod(s.src),'mode')==M.SEQP)?60:12;  // notes play in tune
  if(t.q==2&&+V[p+'decay']>=3990)o[p+'decay']=300;  // it plays the whole sample: nothing to make shorter or longer
  await setMany(o);toast(`${modSrcName(s.src)} moves the ${PINL[t.q]}`);render();cableInfo(ev,'um',t.pad*4+t.q);return;}
 if(t.kind=='dmod'){await setv('dist.drive_in',s.src);toast(`${modSrcName(s.src)} moves the drive`);render();cableInfo(ev,'dmod',0);return;}
 if(t.kind=='distin'){let m=+V['dist.pads'];if(s.ply)m|=1<<s.ply-1;else N8.forEach(i=>{if(!isPly(i))m|=1<<i;});
  const js=[0,1,2].filter(dOn);await setMany({'dist.pads':m});await jacksFree(js);toast(s.ply?'This sample goes through the distortion':'The samples go through the distortion');render();return;}
 if(s.voct==4&&(t.kind=='vin'||t.kind=='jack')){const cv=t.kind=='jack',j=+t.id.slice(1),d=cv?2:t.voct,o={};
  if(s.dist)Object.assign(o,outTo('dist.out',d));else if(s.ply)Object.assign(o,outTo(`pad${s.ply}.out`,d));
  else N8.filter(i=>!isPly(i)&&!inDist(i)).forEach(i=>Object.assign(o,outTo(`pad${i+1}.out`,d)));
  Object.assign(o,cv?smpTo(j):{[d?'voct.b':'voct.a']:4});await setMany(o);
  toast(cv?`CV ${j+1} plays samples (12 bit). One CV jack at a time can do that`:`V/oct ${d?'B':'A'} plays samples: patch it to a mixer, SW3 at -5..+5 V`);render();return;}
 if(t.kind=='tin')return plugTrig(t.key,s.trig,t.id,`${trigNames()[s.trig]} → ${tinName(TIN.find(x=>x.k==t.key))}`);
 if(t.kind=='jack'&&s.mv)return voiceToJack(s.mv,+t.id.slice(1));
 if(t.kind=='jack'){const j=+t.id.slice(1);if(val(j,'jackkind')==4)await setMany(plugJack(j,-1));await setMany(s.from!==undefined?plugJack(j,s.from,s.jo):{[K(j,'jackkind')]:s.trig!==undefined?1:2,[K(j,'jacksrc')]:s.trig??s.src});
  toast(`CV ${j+1} jack plays ${jackText(j)}`);render();return;}
 if(t.kind=='vin'&&s.from!==undefined){await setv(t.voct?'voct.b':'voct.a',9+s.from);toast(`V/oct ${t.voct?'B':'A'} plays ${mName(s.from)}`);render();return;}
 if(t.kind=='retrigin')return plugTrig(K(t.mod,'retrig'),s.trig,t.id,`${trigNames()[s.trig]} restarts ${mName(t.mod)}`);
 if(t.kind=='modin')return modCable(s,t,ev);
 if(t.isB)return plugTrig(K(t.mod,'inb'),s.trig,t.id,`${trigNames()[s.trig]} is input B of ${mName(t.mod)}`);
 if(t.kind=='padin'){const f=V[`pad${t.pad+1}.file`];return plugTrig(`pad${t.pad+1}.trig`,s.trig,t.id,`${trigNames()[s.trig]} plays pad ${t.pad+1}: ${f||'click the block to choose its sound'}`);}
 if(t.kind=='trigin'){const i=t.mod,m=val(i,'mode'),o={[K(i,'gate')]:s.trig};let msg='';
  if(!usesTrig(m)){const nm=m==M.LFO?M.LFOG:(m==M.OFF?M.ENV:M.GATE);o[K(i,'mode')]=nm;msg=` (it is now: ${C['out.mode'][nm]})`;}
  if(!msg)return plugTrig(K(i,'gate'),s.trig,t.id,`${trigNames()[s.trig]} ${m==M.LOGIC?'is input A of':'triggers'} ${mName(i)}`);
  await setMany(o);toast(`${trigNames()[s.trig]} triggers ${mName(i)}`+msg);}
 if(s.kind=='pitch'){const o={[t.voct?'voct.b':'voct.a']:s.seq?seqV(s.seq,t.voct):s.voct};
  await setMany(o);toast(`V/oct ${t.voct?'B':'A'} plays ${s.seq?'sequencer '+s.seq:C['voct.a'][s.voct]}`);}
 render();}
// A cable into a module's "mod" input (from a module output, MIDI, an audio level, a gate or a button)
async function modCable(s,t,ev){let n=0;for(let k=1;k<=NMOD;k++)if(!+V[`mod${k}.src`]){n=k;break;}
 if(!n)return toast('All 24 cables between modules are in use: remove one first');
 const i=t.mod,m=val(i,'mode'),par=t.par??(m==M.ENV?4:m==M.FIX?8:(m==M.LFO||m==M.LFOG)?0:m==M.SH||m==M.QUANT||m==M.WOB?2:9);
 const o={[`mod${n}.src`]:s.src,[`mod${n}.to`]:i,[`mod${n}.param`]:par,[`mod${n}.amount`]:pdef(i,par)};if(m==M.SH&&!mods().some(x=>x.to==i))o[K(i,'depth')]=0;  // S&H: hold this signal 1:1, without the random part
 if(s.src==1)o[`mod${n}.cc`]=S.midi&&S.midi.cc>=0?S.midi.cc:1;
 await setMany(o);SEL='mod:'+n;render();cablePop(ev,n);}
// ---------------------------------------------------------------- pop-ups
function pop(ev,html){const p=$('pop');p.dataset.ctl='';p.innerHTML='<span class="x" onclick="closePop()">&times;</span>'+html;p.style.display='block';
 const r=p.getBoundingClientRect();p.style.left=Math.min(innerWidth-r.width-10,Math.max(10,ev.clientX+12))+'px';p.style.top=Math.min(innerHeight-r.height-10,Math.max(60,ev.clientY-20))+'px';initKnobs(p);}
// The function menu of a button or gate jack in the patch-cable view; id = 'btn0'..'gate7'
function ctlFill(id){const g=id.slice(0,-1),i=+id.slice(-1),f=+V[g+(i+1)+'.func'];$('pop').innerHTML=`<span class="x" onclick="closePop()">&times;</span><div class="cell" style="border:none;width:220px"><div class="top">${g=='btn'?'BUTTON':'GATE'} ${i+1}</div>${fnSelect(g,i)}<p class="hint small">${f==10?`Shows CV ${i+1} on the module's screen. `:''}It is always a trigger too: drag from its dot.</p></div>`;}
function ctlPop(ev,id){if(DRAG||Date.now()-dragEnd<300)return;pop(ev,'');$('pop').dataset.ctl=id;ctlFill(id);}
function closePop(){$('pop').style.display='none';SEL=null;render();}
// Which CV jacks play module i: click to plug in or out (none = the module only works inside)
function jackChips(i){const on=N8.filter(j=>!val(j,'jackkind')&&onJ(j)==i);return `<div class="row" id="jch"><span class="hint small">plays on</span>${N8.map(j=>`<span class="chip${on.includes(j)?' on':''}" onclick="jackTog(${i},${j})">CV ${j+1}</span>`).join('')}<span class="hint small">${on.length?'':'nothing: internal'}</span></div>`;}
async function jackTog(i,j){await setMany(plugJack(j,!val(j,'jackkind')&&onJ(j)==i?-1:i));const e=$('jch');if(e)e.outerHTML=jackChips(i);drawPatch();}
let dragEnd=0;function modPop(ev,i){if(DRAG||Date.now()-dragEnd<300)return;pop(ev,modPanel(i,1).replace('style="','style="border:none;background:none;')+(val(i,'mode')?jackChips(i)+`<div class="row"><button class="bad" onclick="removeModule(${i})">Remove ${mName(i)}</button></div>`:''));setTimeout(()=>{drawScope(i);drawSteps(i);},0);}
function seqPop(ev,n){if(DRAG||Date.now()-dragEnd<300)return;pop(ev,`<div style="width:300px">${seqPanel(n).replace('style="','style="border:none;background:none;width:auto;')}<div class="row"><button class="bad" onclick="removeSeq(${n})">Remove sequencer ${n}</button></div></div>`);}
function cablePop(ev,n){ev.stopPropagation&&ev.stopPropagation();const x=mods().find(m=>m.n==n);if(!x)return;
 const wd=val(x.to,'mode')==M.WOB&&x.param==1,sp=wd?{k:`mod${n}.amount`,min:-.5,max:.5,step:.001,f:v=>(v>0?'+':'')+Math.round(v*1200)+' ct',label:'amount',col:'var(--mod)'}:{k:`mod${n}.amount`,min:-PMAX[x.param],max:PMAX[x.param],step:PMAX[x.param]>=100?1:0.01,f:v=>(v>0?'+':'')+(Math.abs(v)>=100?Math.round(v):v.toFixed(2))+' '+PUNIT[x.param],label:'amount',col:'var(--mod)'};
 pop(ev,`<div style="min-width:250px"><b>CABLE ${n}</b>
  <div class="row">from <b>${x.src==1?'MIDI CC':modSrcName(x.src)}</b>${x.src==1?` <input type="number" min="0" max="127" value="${x.cc}" onchange="setv('mod${n}.cc',this.value).then(render)" style="width:60px"> <button onclick="learn(${n})" id="lrn">learn</button>`:''}</div>
  <div class="row">to <b>${mName(x.to)}</b> <select onchange="setMany({'mod${n}.param':this.value,'mod${n}.amount':pdef(${x.to},+this.value)}).then(()=>{render();cablePop(event,${n})})">${ownIn(val(x.to,'mode'))?ownIn(val(x.to,'mode')).map(([v,t])=>`<option value="${v}"${(v==2?!ownIn(val(x.to,'mode')).some(o=>o[0]!=2&&o[0]==x.param):v==x.param)?' selected':''}>${t}</option>`).join(''):opts(C['mod.param'],0,x.param)}</select></div>
  <div style="width:320px;margin:10px 0">${knob(sp)}</div><p class="hint" style="max-width:320px">value = slider + amount &times; source. Source: CC, mod wheel, velocity 0..1; a CV = its volts / 5; bend -1..+1.</p>
  <div class="row"><button class="bad" onclick="unplug('mod',${n})">Remove cable</button></div></div>`);}
function cableInfo(ev,t,n){if(t=='join'){const j=joinList().find(x=>x.s==n);if(!j)return;return pop(ev,`<b>${trigNames()[j.src]} &rarr; ${jName(j.to)}</b><p class="hint">One of ${joinsAt(JIN[j.to].k).length+1} cables into this input: each of them does it.</p><button class="bad" onclick="unplug('join',${n})">Remove cable</button>`);}
 if(t.startsWith('gatein.'))return pop(ev,`<b>${C[t][+V[t]]}: ${({'gatein.clock':'clock in','gatein.reset':'reset to step 1','gatein.run':'run / stop'})[t]}</b><div class="row"><button class="bad" onclick="setv('${t}',0).then(closePop)">Remove cable</button></div>`);
 if(t=='um'){const i=n>>2,q=n&3,k=`pad${i+1}.${PIN[q]}`;return pop(ev,`<div style="width:330px"><b>${modSrcName(pinV(i,q))} &rarr; ${PINL[q]}</b><div style="margin:10px 0">${knob({k:k+'_amt',min:-PINM[q],max:PINM[q],step:q==3?.01:q?.1:1,f:v=>(v>0?'+':'')+(q==3?Math.round(v*100)+' %':q?v.toFixed(1)+' x2':Math.round(v)+' st'),label:'amount',col:'var(--mod)'})}</div>
  <p class="hint small">${['At full source (5 V, or a gate or button that is on) the pitch moves this much. For notes: 60 st = in tune, C3 = the original pitch.','At full source: +1 = twice as long, -1 = half.','At full source: +1 = a decay twice as long, -1 = half.','Adds distortion.'][q]}</p><button class="bad" onclick="unplug('um',${n})">Remove cable</button></div>`);}
 if(t=='dmod')return pop(ev,`<div style="width:330px"><b>${modSrcName(+V['dist.drive_in'])} &rarr; drive</b><div style="margin:10px 0">${knob({k:'dist.drive_amt',min:-1,max:1,step:.01,f:v=>(v>0?'+':'')+Math.round(v*100)+' %',label:'amount',col:'var(--mod)'})}</div><button class="bad" onclick="unplug('dmod',0)">Remove cable</button></div>`);
 if(t=='din'||t=='dout')return pop(ev,`<b>${t=='din'?(n>7?'samples':esc(V[`pad${n+1}.file`]||'sample player'))+' &rarr; distortion':'distortion &rarr; '+dName(n)}</b><div class="row"><button class="bad" onclick="unplug('${t}',${n})">Remove cable</button></div>`);
 if(t=='uout')return pop(ev,`<b>${esc(V[`pad${(n>>2)+1}.file`]||'sample player')} &rarr; ${dName(n&3)}</b><div class="row"><button class="bad" onclick="unplug('uout',${n})">Remove cable</button></div>`);
 if(t=='tin'){const x=TIN[n];return pop(ev,`<b>${trigNames()[+V[x.k]]} &rarr; ${tinName(x)}</b>${x.l=='run'?`<div class="trig">on start <select onchange="setv('${x.k.replace('run','start')}',this.value)">${opts(C['seq.start'],0,+V[x.k.replace('run','start')])}</select></div>`:x.l.startsWith('mute')?`<div class="trig">mute inputs <select onchange="setv('drum.mutemode',this.value)">${opts(C['drum.mutemode'],0,+V['drum.mutemode'])}</select></div>`:''}<div class="row"><button class="bad" onclick="unplug('tin',${n})">Remove cable</button></div>`);}
 const what=t=='pad'?`pad ${n+1} (${esc(V[`pad${n+1}.file`])}) plays on ${trigNames()[+V[`pad${n+1}.trig`]]}`:t=='inb'?`input B of ${mName(n)}: ${trigNames()[val(n,'inb')]}`:t=='trig'?`${val(n,'mode')==M.LOGIC?'input A':'the trigger'} of ${mName(n)}: ${trigNames()[val(n,'gate')]}`:t=='jack'?`CV ${n+1} jack plays ${jackText(n)}`
  :t=='retrig'?`${mName(n)} restarts on ${retrigNames()[val(n,'retrig')]}`:`V/oct ${n?'B':'A'}: ${vSeq(n)?'sequencer '+vSeq(n):+V[n?'voct.b':'voct.a']>8?mName(+V[n?'voct.b':'voct.a']-9):C['voct.a'][+V[n?'voct.b':'voct.a']]}`;
 pop(ev,`<b>${what}</b><p class="hint">${t=='pad'?isPly(n)?'Removing it leaves the trigger input empty.':`Removing it sets the pad back to Gate ${n+1}.`:t=='inb'?'Removing it leaves input B empty (always low).':t=='trig'&&val(n,'mode')==M.LOGIC?'Removing it leaves input A empty (always low).':t=='trig'?'Removing it leaves the trigger input empty: the module waits until you patch something else into it.':t=='jack'?`Removing it leaves jack ${n+1} empty (0 V). The module keeps working inside.`:t=='retrig'?'Removing it: no retrigger input.':'Removing it gives the jack back to pitch hold (the tuner).'}</p>
  <button class="bad" onclick="unplug('${t}',${n})">Remove cable</button>`);}
async function unplug(t,n){if(t=='mod'){const x=mods().find(c=>c.n==n),o={[`mod${n}.src`]:0};if(x&&!mods().some(c=>c.n!=n&&shIn(c,x.to)))shFree(x.to,o);await setMany(o);}  // an S&H without input is random again
 else if(t=='join')await setMany({joins:joinText(joinList().filter(j=>j.s!=n))});
 else if(t=='tin')await setv(TIN[n].k,NOTRIG);
 else if(t=='um')await setv(`pad${(n>>2)+1}.${PIN[n&3]}_in`,0);
 else if(t=='uout'||t=='dout'){const k=t=='dout'?'dist.out':`pad${(n>>2)+1}.out`,d=t=='dout'?n:n&3;await setv(k,outI(outM(V[k])&~(1<<d)));await jacksFree([d]);}
 else if(t=='din')await setv('dist.pads',n>7?N8.reduce((m,i)=>isPly(i)?m:m&~(1<<i),+V['dist.pads']):+V['dist.pads']&~(1<<n));
 else if(t=='dmod')await setv('dist.drive_in',0);
 else if(t=='pad')await setv(`pad${n+1}.trig`,padFree(n));else if(t=='trig')await setv(K(n,'gate'),NOTRIG);
 else if(t=='jack')await setMany(plugJack(n,-1));else if(t=='retrig')await setv(K(n,'retrig'),0);else if(t=='inb')await setv(K(n,'inb'),NOTRIG);else await setv(n?'voct.b':'voct.a',0);closePop();}
let learnN=0,learnAt=-1;function learn(n){learnN=n;learnAt=S.midi?S.midi.cc_val+1000*S.midi.cc:-1;$('lrn').textContent='move a knob…';}
// ---------------------------------------------------------------- sequencer: a grid like a DAW piano roll
// The rows are the notes of the chosen key + scale over two octaves (or all 12 = chromatic).
// Key and scale only change what the grid offers; they are remembered in this browser.
const SCALES={'Chromatic':[0,1,2,3,4,5,6,7,8,9,10,11],'Major/Ionian':[0,2,4,5,7,9,11],'Minor/Aeolian':[0,2,3,5,7,8,10],'Dorian':[0,2,3,5,7,9,10],
 'Phrygian':[0,1,3,5,7,8,10],'Lydian':[0,2,4,6,7,9,11],'Mixolydian':[0,2,4,5,7,9,10],'Locrian':[0,1,3,5,6,8,10],'Pentatonic minor':[0,3,5,7,10],
 'Pentatonic major':[0,2,4,7,9],'Blues':[0,3,5,6,7,10],'Harmonic minor':[0,2,3,5,7,8,11]};  // same order as scale.h on the module
const KEYS=['C','Db','D','Eb','E','F','F#','G','Ab','A','Bb','B'],NAME=n=>KEYS[n%12]+(Math.floor(n/12)-1);
// The grid's key + scale are the module's own (scale.key / scale.type): the quantizer, MIDI and
// the sequencer on the module use the same one, so the grid shows what the module plays.
// v3.28: 8 banks per sequencer, each with its own notes and length. Bank 1 is seq.notes / seq.steps,
// bank n is seq.b<n> / seq.b<n>steps; everything else is shared by the banks.
const bKey=(n,b,k)=>(n==2?'seq2.':'seq.')+(k=='x'||k=='v'?k+b:b>1&&k=='notes'?'b'+b:b>1&&k=='steps'?'b'+b+'steps':k);
// All 64 steps of a bank: 1-16 are 'notes', 17-64 two hex digits each in 'x'
const joinNotes=(a,h)=>Array.from({length:64},(_,i)=>i<16?+(a||[])[i]||0:parseInt((h||'').substr((i-16)*2,2),16)||0);
const allNotes=(n,b)=>joinNotes(V[bKey(n,b,'notes')],V[bKey(n,b,'x')]);
const playBank=n=>(S.seq&&S.seq[n==2?'bank2':'bank'])||+V[(n==2?'seq2':'seq')+'.bank']+1||1;
let SQ=1,EB=[0,0];const bankOf=()=>EB[SQ-1]||(EB[SQ-1]=playBank(SQ));  // which sequencer and which bank the grid shows
const Q=k=>bKey(SQ,bankOf(),k),QN=()=>sqAll().n.slice(SP*16,SP*16+16);
// v3.44: a bank has up to 64 steps. 1-16 are 'notes', 17-64 are in 'x' (hex), and 'v' has a digit per step for how
// hard it is played (15 = held on from the step before). The grid shows 16 at a time: page SP.
let SP=0;
function sqAll(){const v=V[Q('v')]||'';return {n:allNotes(SQ,bankOf()),
 v:Array.from({length:64},(_,i)=>parseInt(v[i^1],16)||0)};}
const noteText=(q,b,a)=>({[bKey(q,b,'notes')]:a.n.slice(0,16).join(','),[bKey(q,b,'x')]:a.n.slice(16).map(n=>n.toString(16).padStart(2,'0')).join('').replace(/(00)+$/,''),
 [bKey(q,b,'v')]:a.v.map((_,i)=>a.v[i^1].toString(16)).join('').replace(/(00)+$/,'')});
const sqText=a=>noteText(SQ,bankOf(),a);
const sendAll=a=>setMany(sqText(a)).then(()=>drawRoll2());
function seqPage(p){SP=p;drawSeqTop();fitRoll();drawRoll2();}
const bFull=(n,b)=>(V[bKey(n,b,'notes')]||[]).some(x=>x)||!!V[bKey(n,b,'x')];
// Choosing a bank shows it here, and the module goes to it at the next bar
async function bankSel(b){EB[SQ-1]=b;if(S.seq)S.seq[SQ==2?'bank2':'bank']=b;await setv((SQ==2?'seq2':'seq')+'.bank',b-1);post(`/api/seqbank?s=${SQ}&b=${b}`);drawSeqTop();fitRoll();drawRoll2();}
async function bankCopy(){const to=[1,2,3,4,5,6,7,8].find(b=>!bFull(SQ,b));if(!to)return toast('All 8 banks are in use');const t=sqText(sqAll());await setMany({[bKey(SQ,to,'notes')]:t[Q('notes')],[bKey(SQ,to,'x')]:t[Q('x')],[bKey(SQ,to,'v')]:t[Q('v')],[bKey(SQ,to,'steps')]:V[Q('steps')]});await bankSel(to);toast('Copied to bank '+to);}
async function bankButton(){await setMany({'btn8.func':14});drawSeqTop();toast('Button 8 goes to the next bank, on the bar');}
let rollKey=0,rollScale='Chromatic',rollBase=+(localStorage.sb||36),rollDrag=null;
function rollRows(){const sc=SCALES[rollScale]||SCALES.Chromatic,r=[];for(let n=rollBase;n<=rollBase+24;n++)if(sc.includes(((n-rollKey)%12+12)%12))r.push(n);return r.reverse();}
function drawSeqTop(){syncScale();knN=1000;const pages=Math.ceil(+V[Q('steps')]/16)||1;SP=Math.min(SP,pages-1);$('seqTop').innerHTML=`
 ${knob({k:'clock.bpm',min:20,max:300,step:0.5,f:v=>v.toFixed(1)+' bpm',label:'Tempo',col:'var(--hi)'})}
 <div class="seg">${KEYS.map((k,i)=>`<span class="${i==rollKey?'on':''}" onclick="setKey(${i})">${k}</span>`).join('')}</div>
 <div class="seg">${Object.keys(SCALES).map(k=>`<span class="${k==rollScale?'on':''}" onclick="setScale('${k}')">${k}</span>`).join('')}</div>
 <div class="seqrow"><div><label>bank</label><div class="seg" id="sqBank">${[1,2,3,4,5,6,7,8].map(b=>`<span class="${b==bankOf()?'on':''}" style="${bFull(SQ,b)?'font-weight:800':'opacity:.6'}" onclick="bankSel(${b})">${b}</span>`).join('')}</div></div>
  <button onclick="bankCopy()">Copy to a free one</button><button onclick="saveBank()">Save as MIDI clip</button><button onclick="bankButton()">Panel button 8 = next bank</button><span class="hint">${N8.some(b=>+V[`btn${b+1}.func`]==14)?'Next bank is on button '+N8.filter(b=>+V[`btn${b+1}.func`]==14).map(b=>b+1).join(', ')+': both sequencers and the drums move together':'Empty banks are skipped'}</span></div>
 <div class="seqrow">
  <div><label>clock</label><div class="seg">${C['clock.source'].map((n,k)=>`<span class="${k==+V['clock.source']?'on':''}" onclick="setv('clock.source',${k}).then(drawSeqTop)">${n}</span>`).join('')}</div></div>
  <div><label>step</label><select onchange="setv('${Q('div')}',this.value)">${opts(C['seq.div'],0,+V[Q('div')])}</select></div>
  <div><label>direction</label><div class="seg">${C['seq.direction'].map((n,k)=>`<span class="${k==+V[Q('direction')]?'on':''}" onclick="setv('${Q('direction')}',${k}).then(drawSeqTop)">${n}</span>`).join('')}</div></div>
  <div><label>MIDI key transposes</label><div class="seg"><span class="${+V['seq.keytranspose']?'':'on'}" onclick="setv('seq.keytranspose',0).then(drawSeqTop)">off</span><span class="${+V['seq.keytranspose']?'on':''}" onclick="setv('seq.keytranspose',1).then(drawSeqTop)">on</span></div></div>
  <div><label>notes in key</label><div class="seg"><span class="${+V['scale.seq']?'on':''}" onclick="setv('scale.seq',1-V['scale.seq']).then(drawSeqTop)">sequencer</span><span class="${+V['scale.midi']?'on':''}" onclick="setv('scale.midi',1-V['scale.midi']).then(drawSeqTop)">MIDI</span></div></div>
  <div><label>pitch goes to</label><div class="seg">${[0,1].map(o=>`<span class="${vSeq(o)==SQ?'on':''}" onclick="seqPitch(${o})">V/oct ${'AB'[o]}</span>`).join('')}</div></div></div>
 <div class="seqrow"><div><label>gate triggers</label><div class="seg">${N8.map(n=>`<span class="${usesTrig(val(n,'mode'))&&val(n,'gate')==11+SQ?'on':''}" onclick="seqTrig(${n})">CV ${n+1}</span>`).join('')}</div></div>
  ${SQ==2?`<div><label>sequencer 2</label><div class="seg"><span class="${+V['seq2.on']?'on':''}" onclick="setv('seq2.on',1).then(drawSeqTop)">on</span><span class="${+V['seq2.on']?'':'on'}" onclick="setv('seq2.on',0).then(drawSeqTop)">off (follows sequencer 1)</span></div></div>`
   :+V['seq.source']?`<div class="bad">The song plays now. <button onclick="setv('seq.source',0).then(drawSeqTop)">Play these steps</button></div>`:''}</div>
 <div class="seqrow">${tinSel(Q('run'),'run while high','drawSeqTop')}${+V[Q('run')]!=NOTRIG?`<div class="trig">on start <select onchange="setv('${Q('start')}',this.value)">${opts(C['seq.start'],0,+V[Q('start')])}</select></div>`:''}${tinSel(Q('dir_in'),'reverse while high','drawSeqTop')}${tinSel(Q('reset'),'reset to step 1','drawSeqTop')}${tinSel(Q('next'),'next bank','drawSeqTop')}${tinSel(Q('prev'),'previous bank','drawSeqTop')}</div>
 <div style="display:grid;grid-template-columns:repeat(3,1fr);gap:18px">
  ${knob({k:Q('steps'),min:1,max:64,step:1,f:v=>v+' steps',label:'Length',col:'var(--hi)',on:drawRoll2})}
  ${knob({k:Q('gate'),min:5,max:100,step:1,f:v=>v+' %',label:'Gate',col:'var(--hi)'})}
  ${knob({k:Q('transpose'),min:-24,max:24,step:1,f:v=>(v>0?'+':'')+v+' st',label:'Transpose',col:'var(--hi)'})}</div>
 ${pages>1?`<div class="seqrow"><div><label>steps shown</label><div class="seg" id="sqPage">${Array.from({length:pages},(_,p)=>`<span class="${p==SP?'on':''}" onclick="seqPage(${p})">${p*16+1}-${p*16+16}</span>`).join('')}</div></div></div>`:''}`;initKnobs($('seqTop'));}
function syncScale(){rollKey=+V['scale.key']||0;rollScale=Object.keys(SCALES)[+V['scale.type']||0]||'Chromatic';}
function setKey(k){setv('scale.key',k).then(()=>{syncScale();drawSeqTop();drawRoll2();});}
function setScale(k){setv('scale.type',Object.keys(SCALES).indexOf(k)).then(()=>{syncScale();drawSeqTop();drawRoll2();});}
function rollGeo(){const c=$('roll2'),r=c.getBoundingClientRect(),dpr=devicePixelRatio||1;if(c.width!=Math.round(r.width*dpr)){c.width=Math.round(r.width*dpr);c.height=Math.round(r.height*dpr);}
 const rows=rollRows(),KW=60*dpr,g=2*dpr,cw=(c.width-KW)/16,rh=c.height/rows.length;return {c,dpr,KW,cw,rh,rows,g};}
function drawRoll2(){const {c,dpr,KW,cw,rh,rows,g:gp}=rollGeo(),g=c.getContext('2d'),ns=QN(),steps=+V[Q('steps')]-SP*16,vs=sqAll().v.slice(SP*16);
 const cl={};['--panel2','--cell','--cell2','--root','--rootoff','--now','--note','--noteoff','--notenow','--txt','--dim','--hi','--raise','--panel'].forEach(k=>cl[k]=cssv(k));
 g.fillStyle=cl['--panel2'];g.fillRect(0,0,c.width,c.height);
 const now=S.seq&&S.seq.running?(playBank(SQ)!=bankOf()?-1:SQ==2?S.seq.step2??-1:S.seq.step)-SP*16:-1;
 rows.forEach((n,r)=>{const y=r*rh,root=((n-rollKey)%12+12)%12==0;
  g.fillStyle=cl['--raise'];g.fillRect(0,y+gp/2,KW-gp,rh-gp);if(root){g.fillStyle=cl['--hi'];g.fillRect(0,y+gp/2,3*dpr,rh-gp);}
  g.fillStyle=root?cl['--hi']:cl['--dim'];g.font=`${root?700:500} ${Math.min(13,rh/dpr*0.5)*dpr}px 'Segoe UI',system-ui`;g.textAlign='center';g.textBaseline='middle';g.fillText(rollScale=='Chromatic'?NAME(n):KEYS[n%12]+(root?Math.floor(n/12)-1:''),KW/2,y+rh/2);
  for(let s=0;s<16;s++){const x=KW+s*cw;let col=root?cl['--root']:cl['--cell'];if(s>=steps)col=root?cl['--rootoff']:cl['--cell2'];if(s==now)col=cl['--now'];
   g.fillStyle=col;g.fillRect(x+gp/2+(s%4==0?gp/2:0),y+gp/2,cw-gp-(s%4==0?gp/2:0),rh-gp);}});
 for(let s=0;s<16;s++){const n=ns[s];if(!n)continue;let r=rows.indexOf(n),out=r<0;
  if(out){r=0;let best=1e9;rows.forEach((m,k)=>{if(Math.abs(m-n)<best){best=Math.abs(m-n);r=k;}});}  // off-scale / out of view: nearest row, outlined
  const tie=vs[s]==15&&s>0&&ns[s-1]==n,x=KW+s*cw+(tie?-gp:gp/2+(s%4==0?gp/2:0)),y=r*rh+gp/2,w=tie?cw+gp/2:cw-gp-(s%4==0?gp/2:0),h=rh-gp;
  if(out){g.strokeStyle=cl['--note'];g.lineWidth=2*dpr;g.strokeRect(x+dpr,y+dpr,w-2*dpr,h-2*dpr);g.fillStyle=cl['--txt'];g.font=`${10*dpr}px system-ui`;g.textAlign='left';g.fillText(NAME(n),x+5*dpr,y+h/2);}
  else{g.fillStyle=s>=steps?cl['--noteoff']:s==now?cl['--notenow']:cl['--note'];const rr=Math.min(5*dpr,h/3);g.beginPath();g.roundRect?g.roundRect(x,y,w,h,rr):g.rect(x,y,w,h);g.fill();g.fillStyle=cl['--panel'];g.fillRect(x+w-5*dpr,y+h*0.25,1.5*dpr,h*0.5);}}}
function rollHit(ev){const {c,dpr,KW,cw,rh,rows}=rollGeo(),r=c.getBoundingClientRect(),x=(ev.clientX-r.left)*dpr,y=(ev.clientY-r.top)*dpr;
 const k=Math.max(0,Math.min(rows.length-1,Math.floor(y/rh)));return {s:Math.floor((x-KW)/cw),n:rows[k]};}
function initRoll(){const c=$('roll2');
 c.addEventListener('pointerdown',ev=>{const h=rollHit(ev);if(h.s<0||h.s>15)return;c.setPointerCapture(ev.pointerId);const ns=QN();
  const erase=ns[h.s]==h.n;ns[h.s]=erase?0:h.n;rollDrag={ns,s:h.s,erase};putPage(ns);drawRoll2();});
 c.addEventListener('pointermove',ev=>{if(!rollDrag)return;const h=rollHit(ev);if(h.s<0||h.s>15)return;const d=rollDrag;
  const want=d.erase?0:h.n;if(d.ns[h.s]!=want&&(h.s!=d.s||!d.erase)){d.ns[h.s]=want;d.s=h.s;putPage(d.ns);drawRoll2();}});
 c.addEventListener('pointerup',()=>{const d=rollDrag;rollDrag=null;if(d)sendNotes(d.ns);});
 c.addEventListener('wheel',ev=>{ev.preventDefault();rollOct(ev.deltaY<0?1:-1);},{passive:false});}
function rollOct(d){rollBase=Math.max(12,Math.min(96,rollBase+(Math.abs(d)>=12?d:d*12)));localStorage.sb=rollBase;drawRoll2();}
function fitRoll(){const ns=QN().filter(n=>n);if(!ns.length)return;const mn=Math.min(...ns),mx=Math.max(...ns);if(mn>=rollBase&&mx<=rollBase+24)return;rollBase=Math.max(12,Math.floor(mn/12)*12);}
const putPage=ns=>{const a=sqAll();ns.forEach((n,i)=>a.n[SP*16+i]=n);V[Q('notes')]=a.n.slice(0,16);V[Q('x')]=sqText(a)[Q('x')];};
const sendNotes=ns=>{const a=sqAll();ns.forEach((n,i)=>a.n[SP*16+i]=n);return sendAll(a);};
function shift(d){const k=+V[Q('steps')],a=sqAll();for(const x of [a.n,a.v]){const o=x.slice(0,k);for(let i=0;i<k;i++)x[i]=o[(i-d+k)%k];}sendAll(a);}
function transpose(d){const a=sqAll();a.n=a.n.map(n=>n?Math.min(119,Math.max(24,n+d)):0);sendAll(a);}
function randomize(){const r=rollRows().filter(n=>n<rollBase+24);sendNotes(QN().map(()=>Math.random()<.15?0:r[Math.floor(Math.random()*r.length)]));}  // notes of the key + scale shown
function clearSeq(){sendAll({n:Array(64).fill(0),v:Array(64).fill(0)});}
// ---- the window with sequencer 1, sequencer 2 and the song; opened from the rack and the patch cables
let SEQWIN=0;  // 0 = closed, 1 / 2 = that sequencer, 3 = song, 4 = drums, 5 = clips
function openSeq(n){SEQWIN=n;if(n<3){SQ=n;EB[n-1]=playBank(n);}closePopQuiet();$('seqdlg').style.display='block';drawSeqWin();}
function closeSeq(){SEQWIN=0;$('seqdlg').style.display='none';render();}
function drawSeqWin(){if(!SEQWIN)return;$('seqTabs').innerHTML=['Sequencer 1','Sequencer 2','Song / MIDI file','Drum sequencer','Clips from Ableton'].map((t,k)=>`<span class="${k+1==SEQWIN?'on':''}" onclick="openSeq(${k+1})">${t}</span>`).join('');
 $('seq').style.display=SEQWIN<3?'':'none';$('song').style.display=SEQWIN==3?'':'none';$('drums').style.display=SEQWIN==4?'':'none';$('clips').style.display=SEQWIN==5?'':'none';if(SEQWIN==4)return drawDrums();if(SEQWIN==5)return drawClips();if(SEQWIN<3){drawSeqTop();fitRoll();drawRoll2();}else{drawSongCtl();showSong();}}
// ---- the drum sequencer (v3.25): 8 lanes of 'x' and '-' (drum.1 .. drum.8), one per sample pad
let REC=[0,0,-1],recT=0,DP=null;  // REC = state, beat, number of takes; DP = painting: {l, on}
// v3.26: 8 patterns. EP = the one in the window, 1..8. Pattern 1 is drum.1 .. drum.8, the others patN.1 .. patN.8
let EP=0;const pKey=(l,p)=>(p>1?'pat'+p+'.':'drum.')+(l+1),pSteps=p=>(p>1?'pat'+p:'drum')+'.steps',playPat=()=>S.drum_pat||+V['drum.pattern']+1;
const lane=(l,p=EP||1)=>V[pKey(l,p)]||'',dHit=(l,s,p=EP||1)=>lane(l,p)[s]=='x',pFull=p=>N8.some(l=>lane(l,p).includes('x')),padName=l=>V[`pad${l+1}.file`]||'pad '+(l+1);
const dseqUsed=()=>+V['drum.on']||tinUsed('q0')||N8.some(l=>trigUsers(54+l).length||padUsers(54+l).length||tinUsers(54+l).length);
// Choosing a pattern shows it here, and the module goes to it at the next bar
async function patSel(p){EP=p;S.drum_pat=p;await setv('drum.pattern',p-1);post('/api/drumpat?p='+p);drawDrums();}
async function patCopy(){const to=[1,2,3,4,5,6,7,8].find(p=>!pFull(p));if(!to)return toast('All 8 patterns are in use');const o={[pSteps(to)]:V[pSteps(EP)]};N8.forEach(l=>o[pKey(l,to)]=lane(l));await setMany(o);await patSel(to);toast('Copied to pattern '+to);}
async function laneMute(l){await setv('drum.mutes',+V['drum.mutes']^1<<l);drawDrums();}
// v3.28: what a person can play drum l with (that is also what Record listens to)
const isLive=t=>t<=10||(t>=32&&t<=41)||(t>=72&&t<78);  // gates, MIDI, audio in, panel buttons, single MIDI keys: the same list as in modengine.cpp
function playedBy(l){const t=+V[`pad${l+1}.trig`],u=[];if(V[`pad${l+1}.file`]&&isLive(t))u.push(trigNames()[t]);if(+V[`btn${l+1}.func`]==12)u.push('Button '+(l+1));if(+V[`gate${l+1}.func`]==12&&t!=l)u.push('Gate '+(l+1));return u.join(' + ');}
let DRIN=false;
function drawDrums(){if(!EP)EP=playPat();const n=+V[pSteps(EP)],mu=+V['drum.mutes'],rb=+V['drum.recbeats'],pb=N8.filter(b=>+V[`btn${b+1}.func`]==13),sel=(a,k)=>a.map(([v,t])=>`<span class="${+V[k]==v?'on':''}" onclick="setv('${k}',${v}).then(drawDrums)">${t}</span>`).join('');
 $('drTop').innerHTML=`<div class="seqrow"><button id="recBtn" onclick="recPress()"></button>
  <div><label>for</label><div class="seg">${sel([[0,'until I stop'],[4,'4 beats'],[8,'8'],[16,'16'],[32,'32']],'drum.recbeats')}</div></div>
  <div><label>recording</label><div class="seg">${sel([[0,'adds to the pattern'],[1,'starts a new one']],'drum.recnew')}</div></div></div>
 <div class="seqrow"><div class="seg">${sel([[0,'Off'],[1,'On']],'drum.on')}</div>
  <div><label>pattern</label><div class="seg" id="drPat">${[1,2,3,4,5,6,7,8].map(p=>`<span class="${p==EP?'on':''}" style="${pFull(p)?'font-weight:800':'opacity:.6'}" onclick="patSel(${p})">${p}</span>`).join('')}</div></div><button onclick="patCopy()">Copy to a free one</button><button onclick="saveDrums()">Save as MIDI clip</button>
  <div><label>length</label><div class="seg">${sel([[16,'1 bar'],[32,'2'],[48,'3'],[64,'4']],pSteps(EP))}</div></div>
  <div><label>steps of</label><select onchange="setv('drum.div',this.value).then(drawDrums)">${opts(C['drum.div'],0,+V['drum.div'])}</select></div>
  <div><label>plays the sample pads</label><div class="seg">${sel([[1,'yes'],[0,'no, triggers only']],'drum.pads')}</div></div>
  <span style="flex:1"></span><button onclick="drumClear()">Clear</button></div>
 <div class="seqrow"><button onclick="drumButtons()">Panel buttons 1-7 = drums, 8 = record</button><span class="hint">${pb.length?'Record is on button '+pb.map(b=>b+1).join(', '):'No panel button records yet'}</span></div>
 <details id="drIn"${DRIN?' open':''} ontoggle="DRIN=this.open"><summary class="hint">Inputs: next / previous pattern and a mute per drum</summary><div class="seqrow">${tinSel('drum.next','next pattern','drawDrums')}${tinSel('drum.prev','previous pattern','drawDrums')}<div class="trig">mute inputs <select onchange="setv('drum.mutemode',this.value)">${opts(C['drum.mutemode'],0,+V['drum.mutemode'])}</select></div></div>
  <div class="seqrow">${N8.map(l=>tinSel('drum.mute'+(l+1),'mute '+esc(padName(l)),'drawDrums')).join('')}</div></details>`;
 const g=$('drGrid');g.style.gridTemplateColumns=`150px repeat(${n},minmax(14px,1fr))`;
 g.innerHTML=N8.map(l=>`<span class="nm" title="click = mute" style="cursor:pointer${mu>>l&1?';opacity:.45;text-decoration:line-through':''}" onclick="laneMute(${l})">${esc(padName(l))}<br><small class="hint">${playedBy(l)||(V[`pad${l+1}.file`]?'not played by hand':'no sample yet')}</small></span>`+Array.from({length:n},(_,s)=>`<i data-l="${l}" data-s="${s}" class="${(s>>2)%2?'b':''}${dHit(l,s)?' on':''}"></i>`).join('')).join('');recShow();}
function dPut(l,s,on){const a=lane(l).padEnd(64,'-').split('');a[s]=on?'x':'-';const o={};queueSet(pKey(l,EP),a.join('').replace(/-+$/,''));
 if(on&&!+V['drum.on']){queueSet('drum.on',1);setTimeout(drawDrums,0);}const e=$('drGrid').querySelector(`i[data-l="${l}"][data-s="${s}"]`);if(e)e.classList.toggle('on',on);}
function initDrums(){const g=$('drGrid'),at=ev=>{const e=document.elementFromPoint(ev.clientX,ev.clientY);return e&&e.dataset.l!==undefined&&g.contains(e)?[+e.dataset.l,+e.dataset.s]:null;};
 g.addEventListener('pointerdown',ev=>{const c=at(ev);if(!c)return;ev.preventDefault();DP={l:c[0],on:!dHit(...c)};dPut(...c,DP.on);});
 g.addEventListener('pointermove',ev=>{const c=DP&&at(ev);if(c&&c[0]==DP.l&&dHit(...c)!=DP.on)dPut(...c,DP.on);});addEventListener('pointerup',()=>DP=null);}
async function drumClear(){const o={};N8.forEach(l=>o[pKey(l,EP)]='');await setMany(o);drawDrums();}
async function drumButtons(){const o={};N8.forEach(b=>o[`btn${b+1}.func`]=b<7?12:13);await setMany(o);drawDrums();toast('Buttons 1-7 play the pads, button 8 records');}
// Recording: only while it runs the page asks how far it is, once a second, with a tiny question
function recShow(){const b=$('recBtn');if(!b)return;b.classList.toggle('rec',REC[0]>0);b.textContent=REC[0]==1?`Pattern ${playPat()}: waiting for the downbeat (press = cancel)`:REC[0]==2?`Recording pattern ${playPat()}, beat ${REC[1]+1} (press = stop)`:`Record into pattern ${EP||playPat()}`;}
async function recPress(){if(await post('/api/drumrec')){clearTimeout(recT);recT=setTimeout(recPoll,150);}}
async function recPoll(){let r;try{r=(await (await fetch('/api/drumrec')).text()).split(' ').map(Number);}catch(e){r=REC;}
 if(r[3]!==undefined)S.drum_pat=r[3]+1;if(REC[2]>=0&&r[2]!=REC[2]&&r[3]!==undefined)EP=r[3]+1;await recTake(r[2]);REC=r;recShow();clearTimeout(recT);if(REC[0])recT=setTimeout(recPoll,1000);}
async function recTake(n){if(REC[2]>=0&&n!=REC[2]){REC[2]=n;P=await (await fetch('/api/patch')).json();V=P.values;head();render();toast('Recorded');}REC[2]=n;}
// the block in the patch cables
async function addDrums(x,y){if(x!==undefined){NPOS.q0={x:Math.max(WS.x0,Math.min(WS.x1-NW-20,x-NW/2)),y:Math.max(WS.y0,Math.min(WS.y1-nodeH('q0'),y-20))};keepPos();}
 if(dseqUsed())return toast('The drum sequencer is already here');await setv('drum.on',1);render();toast('Drum sequencer added: it plays the sample pads, click it to edit the steps or to record');}
const onSeq2=o=>{if(SQ==2&&!+V['seq2.on'])o['seq2.on']=1;return o;};  // using sequencer 2 turns it on
async function seqPitch(o){const k=o?'voct.b':'voct.a';await setMany(vSeq(o)==SQ?{[k]:0}:onSeq2({[k]:seqV(SQ,o)}));drawSeqTop();}
async function seqTrig(i){const m=val(i,'mode'),t=11+SQ;if(usesTrig(m)&&val(i,'gate')==t)await setv(K(i,'gate'),i);  // off = its own gate jack again
 else{const o=onSeq2({[K(i,'gate')]:t});if(!usesTrig(m))o[K(i,'mode')]=m==M.LFO?M.LFOG:m==M.OFF?M.ENV:M.GATE;await setMany(o);toast(`Sequencer ${SQ} triggers CV ${i+1} (${C['out.mode'][val(i,'mode')]})`);}drawSeqTop();}
// ---------------------------------------------------------------- live values (LEDs, meters, step)
// v3.15.5: ask again only after the previous answer came (or 3 s passed), every 700 ms, and not
// while this tab is hidden. setInterval(300 ms) kept firing even when the module was slow, so
// requests piled up and could swamp its network stack.
// v3.19.1: "Live" is off by default. Each status answer makes the module's WiFi radio send
// for a moment, and that burst can be heard as a soft plop on a V/oct jack that plays samples. With Live
// off the page asks only every 10 s (enough for names, values and the patch); with Live on it
// asks every 700 ms for moving LEDs, meters and the sequencer step.
let LIVE=localStorage.getItem('live')=='1';
async function runSeq(){const on=!(S.seq&&S.seq.running);if(await post('/api/run?on='+(on?1:0))){if(S.seq)S.seq.running=on;drawRun();}}
// v3.60 how heavy the patch is. This is the real limit, not a number of modules
let heavy=false;
function drawLoad(){const l=S.engine&&S.engine.load,e=$('loadBox');if(l===undefined||!e)return;const n=M16.filter(i=>val(i,'mode')).length;
 e.innerHTML=`load <b style="color:var(--${l>=85?'bad':'txt'})">${l} %</b> &middot; ${n} of 16 modules`+(l>=85?' &middot; this patch is getting too heavy: take out a module, or samples':'');
 if(l>=85&&!heavy)toast(`This patch is heavy: the module is ${l} % busy with the CVs`);heavy=l>=85||(heavy&&l>75);}
function drawRun(){if(S.seq)$('runBtn').innerHTML=S.seq.running?'&#9632; Stop':'&#9654; Start';}
function setLive(on){LIVE=on;localStorage.setItem('live',on?'1':'0');const b=$('liveBtn');if(b){b.textContent=on?'Live: on':'Live: off';b.classList.toggle('on',on);}}
async function poll(){if(!document.hidden){try{await tick();}catch(e){}}setTimeout(poll,LIVE?700:10000);}
async function tick(){try{const ac=new AbortController(),t=setTimeout(()=>ac.abort(),3000);S=await (await fetch('/api/status',{signal:ac.signal})).json();clearTimeout(t);}catch(e){return}
 if((S.swap===false)!=STRAIGHT){STRAIGHT=!STRAIGHT;render();}
 const cv=S.cv||[],tr=S.trig||0,gt=S.gates||0;
 for(let i=0;i<8;i++){const v=cv[i]||0,f=Math.min(1,Math.abs(v)/(BIP[i]?5:10));
  for(const l of [$('led'+i),$('cled'+i)])if(l){l.classList.toggle('on',f>0.05);l.style.opacity=0.35+0.65*f;}
  const t=$('tl'+i);if(t)t.classList.toggle('on',!!(tr>>i&1));
  for(const m of [$('mt'+i),$('cmt'+i)])if(m){const z=BIP[i]?50:0,p=(v-lo(i))/(hi(i)-lo(i))*100;m.style.left=Math.min(z,p)+'%';m.style.width=Math.abs(p-z)+'%';}
  const j=$('jl'+i);if(j)j.style.fill=f>0.05?(v<0?cssv('--bad'):MHEX[val(i,'mode')]):cssv('--raise2');
  if($('rack').style.display!='none'){drawScope(i);drawScope(i,'c');}}
 monWarn(S.mon);drawSw3();drawOct(S.voct_octave);drawZero();if(S.drum_takes!==undefined){await recTake(S.drum_takes);if(S.rec&&!REC[0])recPoll();}
 for(let g=0;g<8;g++){const e=$('pl_g'+g);if(e)e.setAttribute('fill',gt>>g&1?CT:'none');const l=$('gi'+g);if(l)l.classList.toggle('on',!!(gt>>g&1));
  const pd=$('pd'+g);if(pd)pd.classList.toggle('on',!!((S.smp||0)>>g&1));
  const mb=$('mb'+g);if(mb)mb.classList.toggle('on',!!((S.mutes||0)>>g&1));}
 const hz2n=h=>{if(!(h>0))return '';const m=69+12*Math.log2(h/440),n=Math.round(m),c=Math.round((m-n)*100);return note(n)+' '+(c>=0?'+':'')+c+' ct';};
 (S.ch||[]).forEach((c,k)=>{const a=$('af'+k);if(a){a.textContent=c.signal?c.hz.toFixed(2)+' Hz':'no signal';$('an'+k).textContent=c.signal?hz2n(c.hz):'';
   $('al'+k).classList.toggle('on',!!c.signal);$('am'+k).style.width=Math.min(100,(c.vpp||0)/3*100)+'%';}
  const j=k,vv=$('vv'+j);if(vv)vv.textContent=+V[j?'voct.b':'voct.a']==4?(S.smp?'playing':'ready'):(c.out>=0?'+':'')+(+c.out).toFixed(3)+' V';const vn=$('vn'+j);if(vn)vn.textContent=c.signal&&+V[j?'voct.b':'voct.a']!=4?'osc: '+hz2n(c.hz):'';});
 if(S.midi){const mi=$('midiInfo');if(mi)mi.textContent=S.midi.bytes?`last: ch ${S.midi.last_ch}${S.midi.cc>=0?`, CC ${S.midi.cc} = ${S.midi.cc_val}`:''}, ${Math.round((S.midi.age_ms||0)/1000)} s ago`:'nothing received yet';
  const lm=$('ledMidi');if(lm)lm.classList.toggle('on',S.midi.bytes&&S.midi.age_ms<400);
  if(learnN&&S.midi.cc>=0&&S.midi.cc_val+1000*S.midi.cc!=learnAt){const n=learnN;learnN=0;await setv(`mod${n}.cc`,S.midi.cc);toast(`cable ${n} listens to CC ${S.midi.cc}`);render();}}
 drawRun();drawLoad();
 if(S.seq){const ci=$('clkInfo');if(ci)ci.textContent=`${S.seq.bpm.toFixed(1)} BPM${S.seq.ext?' from MIDI':''}, ${S.seq.running?'running':'stopped'}`;
  const lc=$('ledClk');if(lc)lc.classList.toggle('on',S.seq.running&&S.seq.step%2==0);
  $('seqInfo').textContent=`${S.seq.running?'running':'stopped'} - ${S.seq.bpm.toFixed(1)} BPM${S.seq.ext?' (MIDI clock)':''} - step ${S.seq.step+1}${S.seq.step2>=0?' / '+(S.seq.step2+1):''}: ${S.seq.note?note(S.seq.note):'rest'}`;
  if(SEQWIN&&SEQWIN<3&&!rollDrag)drawRoll2();}}
// ---------------------------------------------------------------- patches as cards
function parsePatch(t){const o={};(t||'').split('\n').forEach(l=>{const i=l.indexOf('=');if(i>0&&l[0]!='#')o[l.slice(0,i)]=l.slice(i+1).trim();});return o;}
// v3.21: what a patch does, in words: click a card. Lines the patch does not set keep the defaults.
function patchDetail(name,text,about,wiring){const o=parsePatch(text),g=k=>o[k]!==undefined?+o[k]:undefined,nm=(list,k)=>{const v=g(k);return v===undefined?'':(C[list]||[])[v]||v;};
 const rows=[],row=(k,v,c)=>rows.push(`<tr><td class="k" style="${c?`color:${c}`:''}">${k}</td><td>${v}</td></tr>`);
 if(about)row('About',about);if(wiring)row('Patch it',wiring);
 const cs=g('clock.source');if(cs!==undefined||g('clock.bpm')!==undefined)row('Clock',`${nm('clock.source','clock.source')||'internal'}${g('clock.bpm')?', '+g('clock.bpm')+' BPM':''}`,'var(--clk)');
 const gi=[['gatein.clock','clock in'],['gatein.reset','reset'],['gatein.run','run']].filter(([k])=>g(k)).map(([k,l])=>`${l} = Gate ${g(k)}`);if(gi.length)row('Gate inputs',gi.join(', ')+(g('gatein.clock')?` (one pulse = ${nm('out.div','gatein.div')||'1/16'})`:''),'var(--gate)');
 if(o['seq.notes']){const n=joinNotes(o['seq.notes'].split(','),o['seq.x1']).slice(0,g('seq.steps')||16);row('Sequencer',`${n.length} steps, ${nm('out.div','seq.div')||'1/16'}: `+n.map(x=>x?note(x):'&middot;').join(' '),'var(--clk)');}
 if(g('seq2.on')&&o['seq2.notes'])row('Sequencer 2',`${g('seq2.steps')||16} steps, ${nm('out.div','seq2.div')||'1/16'}: `+joinNotes(o['seq2.notes'].split(','),o['seq2.x1']).slice(0,g('seq2.steps')||16).map(x=>x?note(x):'&middot;').join(' '),'var(--clk)');
 ['seq','seq2'].forEach((q,k)=>{const bn=[2,3,4,5,6,7,8].filter(b=>/[1-9]/.test(o[`${q}.b${b}`]||''));if(bn.length)row(`Sequencer ${k+1} banks`,'1, '+bn.join(', '),'var(--clk)');const l=[['run','runs while'],['dir_in','reverse on'],['reset','reset on'],['next','next bank on'],['prev','previous bank on']].filter(([n])=>g(q+'.'+n)!==undefined&&g(q+'.'+n)!=NOTRIG).map(([n,t])=>t+' '+nm('out.gate',q+'.'+n));if(l.length)row(`Sequencer ${k+1} inputs`,l.join(', '),'var(--clk)');});
 const jl=joinList(o);if(jl.length)row('Extra cables',jl.map(j=>`${(C['out.gate']||[])[j.src]} &rarr; ${JIN[j.to].k}`).join(', '),'var(--clk)');
 if(o['seq.song'])row('Song',o['seq.song'],'var(--clk)');
 ['a','b'].forEach((ab,k)=>{const f=g('voct.'+ab);if(f!==undefined)row(`V/oct ${ab.toUpperCase()}`,(C['voct.a']||[])[f],'var(--pitch)');});
 for(let i=1;i<=16;i++){const m=g(`out${i}.mode`);if(!m)continue;const P=`out${i}.`,bits=[];
  if(usesTrig(m)&&!(m==M.LFOG&&g(P+'gate')==NOTRIG))bits.push('trigger <b>'+nm('out.gate',P+'gate')+'</b>');
  if(m==M.LFO||m==M.LFOG)bits.push((C['out.shape']||['Sine','Triangle','Saw','Square'])[g(P+'shape')||0]+(g(P+'sync')?' '+nm('out.div',P+'div'):g(P+'rate')!==undefined?' '+fHz(g(P+'rate')):''),g(P+'depth')!==undefined?'±'+g(P+'depth')+' V':'');
  if(m==M.ENV)bits.push(['attack_ms','decay_ms','release_ms'].filter(k=>g(P+k)!==undefined).map(k=>k[0].toUpperCase()+' '+fMs(g(P+k))).join(' ')+(g(P+'sustain')!==undefined?' S '+Math.round(g(P+'sustain')*100)+'%':'')+(g(P+'peak')!==undefined?', peak '+g(P+'peak')+' V':''));
  if(m==M.FIX&&g(P+'fixed')!==undefined)bits.push(fV(g(P+'fixed')));
  if(m==M.CLK||m==M.EUC||m==M.DRUM)bits.push('step '+(nm('out.div',P+'div')||'1/4'));
  if(m==M.EUC)bits.push(`${g(P+'hits')??4} hits in ${g(P+'steps')??16}`+(g(P+'rotate')?`, rotate ${g(P+'rotate')}`:''));
  if(m==M.DRUM)bits.push((nm('out.voice',P+'voice')||'Kick')+(g(P+'fill')!==undefined?`, fill ${Math.round(g(P+'fill')*100)}%`:''));
  if(m==M.LOGIC){const op=g(P+'op')||0;bits.push('<b>'+(C['out.op']||[])[op]+'</b>'+(op<=4?' with <b>'+nm('out.gate',P+'inb')+'</b>':''));}
  if(m==M.NOISE&&g(P+'noise'))bits.push(nm('out.noise',P+'noise').toLowerCase());
  if(m==M.WOB)bits.push((nm('out.wobble',P+'wobble')||'Random').toLowerCase()+', '+fWob(g(P+'depth')??.0125)+', '+fHz(g(P+'rate')??.56));
  if(m==M.QUANT)bits.push('notes of '+(g(P+'qscale')?KEYS[g(P+'qkey')||0]+' '+Object.keys(SCALES)[g(P+'qscale')-1]:'the patch\'s scale'));
  if(g(P+'output'))bits.push('gives '+OUTL[g(P+'output')]);
  if((m==M.SH||m==M.NOISE)&&g(P+'depth')!==undefined)bits.push('range ±'+g(P+'depth')+' V');
  if((m==M.EUC||m==M.DRUM)&&g(P+'chance')!==undefined&&g(P+'chance')<1)bits.push(Math.round(g(P+'chance')*100)+'% chance');
  if(g(P+'retrig'))bits.push('restarts on '+nm('out.retrig',P+'retrig'));
  const j=g(P+'jack');if(j!==undefined&&j!=i-1)bits.push(j==8?'<i>internal, not on a jack</i>':`<i>jack plays module ${jMod(j)+1}</i>`);
  row(i<9?`CV ${i}`:`Module ${i}`,`<b style="color:${MHEX[m]}">${C['out.mode'][m]}</b> &middot; `+bits.filter(x=>x).join(' &middot; '),MHEX[m]);}
 for(let i=1;i<=8;i++){const k=g(`out${i}.jackkind`),x=g(`out${i}.jacksrc`)||0;if(k)row(`CV ${i} jack`,k==1?(C['out.gate']||[])[x]:k==2?(C['mod.src']||[])[x]:k==4?'samples':'the same as V/oct '+'AB'[x&1]);}
 if(g('dist.on'))row('Distortion',`${nm('dist.type','dist.type')||'Soft'}, drive ${Math.round((g('dist.drive')??.4)*100)} %, on pads ${N8.filter(i=>g('dist.pads')>>i&1).map(i=>i+1).join(', ')||'none'}, to ${nm('dist.out','dist.out')||'nothing'}`,'var(--pitch)');
 const mo=[...Array.from({length:12},(_,k)=>[`midi.cc${k+1}`,`CC out ${k+1} = CC `,0]),...[1,2,3,4].map(k=>['midi.note'+k,`note ${k} = `,-1]),...[1,2].map(k=>['midi.pc'+k,`program ${k} = `,1])].filter(([k])=>g(k)!==undefined).map(([k,l,a])=>l+(a<0?note(g(k)):g(k)+a));if(mo.length)row('MIDI outputs',mo.join(', '),'var(--gate)');
 for(let n=1;n<=NMOD;n++){const sr=g(`mod${n}.src`);if(!sr)continue;const par=g(`mod${n}.param`)||0,amt=g(`mod${n}.amount`)||0;
  row(`Cable ${n}`,`${sr==1?'CC '+(g(`mod${n}.cc`)||0):(C['mod.src']||[])[sr]} &rarr; ${(g(`mod${n}.to`)||0)<8?'CV':'module'} ${(g(`mod${n}.to`)||0)+1} ${(C['mod.param']||[])[par]} ${amt>0?'+':''}${amt} ${PUNIT[par]||''}`,'var(--mod)');}
 for(const [g_,label,usual] of [['btn','Buttons',10],['gate','Gate functions',11]]){const l=[];for(let b=1;b<=8;b++){const f=g(`${g_}${b}.func`);if(f!==undefined&&f!=usual)l.push(`${b}: ${(C['btn.func']||[])[f]}${isTr(f)?' '+ivName(g(`${g_}${b}.semis`)??12):''}`);}if(l.length)row(label,l.join(', '),'var(--fix)');}
 const pd=N8.filter(i=>o[`pad${i+1}.file`]).map(i=>`${esc(o[`pad${i+1}.file`])} on ${(C['pad.trig']||[])[g(`pad${i+1}.trig`)??i]}`);if(pd.length)row('Samples',pd.join(', '),'var(--pitch)');
 $('dbox').innerHTML=`<span class="x" style="float:right;cursor:pointer" onclick="$('detail').style.display='none'">&times;</span><h2 style="margin-top:0">${name}</h2>${miniRack(o)}
  <table>${rows.join('')}</table><details style="margin-top:12px"><summary class="hint">all settings in the file</summary><pre>${(text||'').replace(/</g,'&lt;')}</pre></details>`;
 $('detail').style.display='block';}
document.addEventListener('click',e=>{if(e.target.id=='detail')e.target.style.display='none';});
function miniRack(o){let h='<div class="mini">';for(let i=1;i<=8;i++){const m=+(o[`out${i}.mode`]||0),sh=+(o[`out${i}.shape`]||0);
  const ic=m==M.LFO||m==M.LFOG?`<svg viewBox="0 0 22 16"><path d="${shapePath(sh,22,16,3)}" stroke="${MHEX[m]}" stroke-width="2" fill="none"/></svg>`:m==M.ENV?`<svg viewBox="0 0 22 16"><path d="M1 15L5 2L10 8L16 8L21 15" stroke="${MHEX[m]}" stroke-width="2" fill="none"/></svg>`:
   m?`<svg viewBox="0 0 22 16"><path d="M1 13L6 13L6 3L15 3L15 13L21 13" stroke="${MHEX[m]}" stroke-width="2" fill="none"/></svg>`:'';
  h+=`<div style="--c:${MHEX[m]}" title="CV ${i}: ${C['out.mode'][m]}">${ic}<span style="color:var(--dim)">${i}</span></div>`;}
 const vn=VO,nm=Object.keys(o).filter(k=>/^mod\d+\.src$/.test(k)&&+o[k]).length;
 return h+`</div><div class="vo">V/oct A <b>${vn[+(o['voct.a']||0)]}</b> B <b>${vn[+(o['voct.b']||0)]}</b>${nm?` &middot; <b>${nm}</b> cable${nm>1?'s':''}`:''}${o['seq.song']?` &middot; song <b>${o['seq.song']}</b>`:''}</div>`;}
const CATS=['Bass','Lead','Pad','Keys','Rhythmic','Drone','Experimental','Drums','Generative','Utilities'];
// v3.41 STY = the patching styles from the module: [{name, about, cables:[[jack, to]]}]
let catFilter=localStorage.cf||'All',sortBy=localStorage.sb||'type',PL=null,PT=[],PR=[],STY=[];
const NOSTY='No fixed cables',groupsOf=()=>sortBy=='style'?[...STY.map(s=>s.name),NOSTY]:[...CATS,'Other'];
const groupOf=it=>sortBy=='style'?(STY.some(s=>s.name==it.style)?it.style:NOSTY):CATS.includes(it.cat)?it.cat:'Other';
function catBar(){if(catFilter!='All'&&!groupsOf().includes(catFilter))catFilter='All';
 $('sortBy').innerHTML=[['type','Type'],['style','Patching style']].map(([k,t])=>`<span class="${k==sortBy?'on':''}" onclick="setSort('${k}')">${t}</span>`).join('');
 $('cats').innerHTML=['All',...groupsOf().filter(c=>c!='Other')].map(c=>`<span class="${c==catFilter?'on':''}" onclick="setCat('${c}')">${c}</span>`).join('');
 const keep=[$('newCat').value,$('newSty').value];$('newCat').innerHTML=CATS.map(c=>`<option>${c}</option>`).join('');
 $('newSty').innerHTML=`<option value="">no fixed cables</option>`+STY.map(s=>`<option>${s.name}</option>`).join('');if(keep[0])$('newCat').value=keep[0];$('newSty').value=keep[1];}
function setSort(k){sortBy=localStorage.sb=k;catFilter=localStorage.cf='All';catBar();drawCards();}
function setCat(c){catFilter=localStorage.cf=c;catBar();drawCards();}
const cableList=s=>`<div class="cables"><p class="hint">${s.about}</p><div>${s.cables.map(([j,t])=>`<span class="${t=='open'?'open':''}"><b>${j}</b> &rarr; ${t}</span>`).join('')}</div></div>`;
// All cards in groups: your own patches first, then the built-in ones
function drawCards(){if(!PL)return;const by={},put=(it,h)=>{const g=groupOf(it);if(catFilter=='All'||g==catFilter)(by[g]=by[g]||[]).push(h);};
 PL.list.forEach((p,k)=>{const o=parsePatch(PT[k]),it={name:p.name,cat:o['meta.category'],style:o['meta.style']},open=`patchDetail(PL.list[${k}].name,PT[${k}])`;
  put(it,`<div class="card${p.name===PL.active?' act':''}"><div class="cat">Yours${it.cat?' &middot; '+it.cat:''}${it.style?' &middot; '+it.style:''}</div><h3 class="lnk" onclick="${open}">${p.name}</h3><div class="lnk" onclick="${open}">${miniRack(o)}</div>
   <div class="btns"><button onclick="${open}">Details</button><button class="pri" onclick="load('${p.name}')">Load</button><button onclick="save('${p.name}')">Overwrite</button>
   <select onchange="remeta('${p.name}','category',this.value)" title="type"><option value="">type&hellip;</option>${CATS.map(c=>`<option${c==it.cat?' selected':''}>${c}</option>`).join('')}</select>
   <select onchange="remeta('${p.name}','style',this.value)" title="patching style"><option value="">no fixed cables</option>${STY.map(s=>`<option${s.name==it.style?' selected':''}>${s.name}</option>`).join('')}</select>
   <a href="/api/patches/file?name=${encodeURIComponent(p.name)}" download="${p.name}.txt"><button>&#8595;</button></a>${listBtn(false,p.name)}<button class="bad" onclick="del('${p.name}')">Delete</button></div></div>`);});
 PR.forEach((p,k)=>put(p,`<div class="card${p.name===PL.active?' act':''}"><div class="cat">${p.cat}${p.style?' &middot; '+p.style:''}</div><h3 class="lnk" onclick="presetDetail(${k})">${p.name}</h3><div class="lnk" onclick="presetDetail(${k})">${miniRack(parsePatch(p.text))}</div><p>${p.about}</p><p class="hint"><b>${p.style?'Set up':'Patch it'}:</b> ${p.wiring}</p>
  <div class="btns"><button class="pri" onclick="preset(${k})">Load</button><button onclick="presetDetail(${k})">Details</button>${listBtn(true,p.name)}</div></div>`));
 $('plist').innerHTML=groupsOf().filter(g=>catFilter=='All'?by[g]||(sortBy=='style'&&g!=NOSTY):g==catFilter).map(g=>{const s=sortBy=='style'&&STY.find(x=>x.name==g);
  return `<div class="grp-h">${g}</div>${s?cableList(s):''}${by[g]?`<div class="cards">${by[g].join('')}</div>`:`<p class="hint">${g=='Tuning'?'No patches: these cables are for the <a href="#tools">Tools</a> tab.':'no patches here yet'}</p>`}`;}).join('');}
// ---------------------------------------------------------------- v3.41 the Tools tab
function drawTools(){$('toolcards').innerHTML=monCard()+qcCard()+thCard()+wuCard()+adCard()+moCard()+octCard()+calCard()+sweepCard();drawMon();drawDrift();moGet();adGet();}
// v3.47 the multi-octave drift test
let OD=null;
const OCTN=['C4','C2','C3','C4','C5','C6','C7','C4'];
function octCard(){return `<div class="card" style="grid-column:1/-1"><h3>Drift test: 6 notes or all 88 keys</h3><p>Every few minutes both oscillators play C4 C2 C3 C4 C5 C6 C7 C4 with exact, uncorrected voltages, and each note is measured. It shows if temperature only shifts the pitch, or also changes the width of the octaves. Between the sweeps they stay on C4 and the drift log goes on. <b>All 88 keys</b> plays A0 to C8 instead, up and down in turns, with C4 again after every 12 keys. One such sweep takes 3 to 5 minutes and a day fills about 0.7 MB, on the SD card if there is one.</p><p class="hint"><b>Patch it:</b> V/oct to the oscillators, their sound straight to IN L and R (not through a VCA). SW3 at &minus;5..+5 V. While it runs the CV outs are at 0 V and MIDI and sequencers don't reach V/oct. After a power cut or an update it goes on by itself.</p>
  <div id="octOut"></div></div>`;}
const hm=s=>String(Math.floor(s/3600)).padStart(2,'0')+':'+String(Math.floor(s/60)%60).padStart(2,'0'),ct2=v=>v==null?'&ndash;':(v>0?'+':'')+v.toFixed(2);
// v3.59 the thermal validation. Its state is OD too (it is the third kind of drift test), OD.th = the live numbers and the table
let thForm='';
// v3.61 Quick Cal and the trims. Its state is in OD.th too: q = the measuring, trim, coef, reft and off = the numbers per oscillator
function qcCard(){return `<div class="card" style="grid-column:1/-1"><h3>Quick Cal and scale trim</h3><p>Did you turn the SCALE screw of an oscillator? This plays C2 to C7 a few times, measures what is still wrong, and suggests how much wider or narrower the octaves must get. The 88 numbers of the table stay as they are. It takes about 45 seconds.</p><p class="hint"><b>Patch it:</b> V/oct to the oscillators, their sound straight to IN L and R, a square wave is the steadiest. SW3 at &minus;5..+5 V.</p><div id="qcHead"></div><div id="qcOut"></div></div>`;}
let qcForm='';
function drawQc(){const o=OD,t=o.th;if(!t||!t.q||!$('qcOut'))return;const q=t.q,busy=q.phase==1||q.phase==3,run=o.state==2;
 const f=[busy,run,q.apply,t.undo,t.old,t.id,t.own,t.play].join();
 const td=(a,u='')=>a.map(v=>`<td>${v==null?'&ndash;':v+u}</td>`).join(''),pm=a=>a.map(v=>v==null?null:(v>0?'+':'')+v.toFixed(2));
 let h='';
 if(busy)h=`<p><b>${q.phase==3?'Checking the new trim':'Measuring'}</b>: ${keyName(q.key)}, ${q.done+1} of ${q.all}</p><progress max="${q.all}" value="${q.done}" style="width:100%"></progress>`;
 else if(q.slope){const c=q.phase==4;h=`<div style="overflow-x:auto"><table><tr class="hint"><td>${c?'after the change':'measured'}</td><td>VCO 1</td><td>VCO 2</td></tr><tr><td>Off per octave</td>${td(pm(q.slope),' ct')}</tr>${c?`<tr><td>Error before (RMS)</td>${td(q.before,' ct')}</tr><tr><td>Expected</td>${td(q.promised,' ct')}</tr><tr><td><b>Measured now</b></td>${td(q.rms,' ct')}</tr>`:`<tr><td>Error now (RMS)</td>${td(q.rms,' ct')}</tr>`}${q.apply?`<tr><td><b>Suggested trim</b></td>${td(pm(q.suggest),' ct/oct')}</tr><tr><td>Expected error with that</td>${td(q.pred,' ct')}</tr>`:''}<tr><td>Result</td>${td(q.say)}</tr></table>
  <table><tr class="hint"><td>still off, ct</td>${['C2','C3','C4','C5','C6','C7'].map(n=>`<td>${n}</td>`).join('')}</tr>${q.ct.map((r,i)=>`<tr><td>VCO ${i+1}</td>${td(pm(r))}</tr>`).join('')}</table></div>`;}
 if(q.note)h+=`<p class="bad">${q.note}</p>`;
 $('qcHead').innerHTML=h;
 // The fields are only drawn again when something else changes them, so typing isn't disturbed
 if(qcForm===f&&$('qcBtns')){qcVals();return;}qcForm=f;
 const inp=(k,i,st,lo,hi)=>`<td><input type="number" data-qc="${k}${i}" step="${st}" min="${lo}" max="${hi}" style="width:92px" onchange="qcSet(${i},'${k}',this.value)"></td>`;
 const row=(n,k,st,lo,hi)=>`<tr><td>${n}</td>${[0,1].map(i=>inp(k,i,st,lo,hi)).join('')}</tr>`;
 $('qcOut').innerHTML=`<div class="btns" id="qcBtns">${busy?'<button class="bad" onclick="thSet(\'do=cancel\')">Stop</button>':run?'<span class="hint">A drift test is running. Stop that one first to measure.</span>':`<button class="pri" onclick="thSet('do=quick')">${q.slope?'Measure again':'Measure'}</button>${q.apply?'<button class="pri" onclick="thSet(\'do=apply\')">Use the suggestion and check it</button>':''}`}${busy?'':'<button onclick="openOct(4)">Open on the module</button>'}</div>
  ${busy?'':`<div class="row"><label><input type="checkbox" style="width:auto;min-width:0"${t.play?' checked':''} onchange="thSet('play='+ +this.checked)"> <b>Correct while playing</b> (MIDI and sequencers). Off = all this only counts in the tests</label></div>
  <div style="overflow-x:auto"><table><tr class="hint"><td></td><td>VCO 1</td><td>VCO 2</td></tr>${row('Scale trim, ct per octave','trim',.01,-30,30)}<tr class="hint"><td>that gives at C2 / C6 / C8</td><td id="qcE0"></td><td id="qcE1"></td></tr>${row('Pitch offset, ct','off',.1,-100,100)}${row('Thermal scale, ct per octave per &deg;C','coef',.01,-10,10)}${row('Table made at, &deg;C','reft',.1,5,45)}</table></div>
  <div class="btns">${t.undo?'<button onclick="thSet(\'do=undo\')">Undo the last change</button>':''}<button onclick="qcZero()">Trims to 0</button>${t.own?'<button onclick="qcTemp()">Thermal numbers as in the table</button>':''}<a href="/thermal.csv?baked=1"><button>&#8595; Table with the trims in it</button></a><a href="/thermal_log.csv"><button>&#8595; List of changes</button></a></div>
  <p class="hint">+ makes the octaves wider. The pitch offset always counts, the others only with Correct while playing on. You hear a change at once, and it is saved by itself after 5 seconds. An A/B test keeps the numbers it began with. If you import a table with the trims in it, they go to 0 by themselves.</p>`}`;qcVals();}
function qcVals(){const t=OD.th;for(const e of document.querySelectorAll('[data-qc]'))if(e!==document.activeElement){const k=e.dataset.qc;e.value=t[k.slice(0,-1)][+k.slice(-1)];}
 for(const i of [0,1])if($('qcE'+i))$('qcE'+i).textContent=[-2,2,4].map(x=>(x*t.trim[i]>0?'+':'')+(x*t.trim[i]).toFixed(1)).join(' / ')+' ct';}
const qcSet=(i,k,v)=>{if(v===''||isNaN(v))return qcVals();return thPost('osc='+(i+1)+'&'+k+'='+(+v));};
async function qcZero(){await thPost('osc=1&trim=0');await thPost('osc=2&trim=0');}
async function qcTemp(){await thPost('osc=1&coef=&reft=');await thPost('osc=2&coef=&reft=');}
function thCard(){return `<div class="card" style="grid-column:1/-1"><h3>Thermal A/B validation</h3><p>Plays all 88 keys and measures every one twice: <b>raw</b>, and then with the voltage <b>corrected</b> for temperature. So you see how well the correction really works, also in a room that is colder than where the table was made. One sweep takes about 6 minutes, a day fills about 2 MB.</p><p class="hint"><b>Patch it:</b> V/oct to the oscillators, their sound straight to IN L and R, a square wave is the steadiest. SW3 at &minus;5..+5 V. First tune both to C4 at 0 V, then leave the knobs alone. After a power cut it goes on by itself, with the table it began with.</p><div id="thOut"></div></div>`;}
// v3.62 the warm-up test (warmup.h). Its state is in OD.warm
function wuCard(){return `<div class="card" style="grid-column:1/-1"><h3>Warm-up test</h3><p>What do the oscillators do in the first hour after they are switched on? <b>Arm</b> it, switch the power off and let everything cool down for a few hours. At the next power on it begins by itself, before the WiFi is there. It keeps playing C1 to C8 and measures every note raw and corrected. One round takes about 40 seconds, so with an interval of 30 seconds they follow each other without a pause.</p><p class="hint"><b>Patch it:</b> V/oct to the oscillators, their sound straight to IN L and R, a square wave is the steadiest. SW3 at &minus;5..+5 V. Don't touch the knobs. The correction while playing does not change.</p><div id="wuHead"></div><div id="wuOut"></div></div>`;}
let wuForm='';const wuS={UNKNOWN:'not known',COLD_START:'cold start',WARM_RESTART:'warm restart',WARMING_UP:'warming up',STABLE:'stable',HEATING:'getting warmer',COOLING:'getting colder'};
function drawWu(){const w=OD&&OD.warm;if(!w||!$('wuOut'))return;const f=[w.run,w.armed,w.sessions].join(),pm=a=>a.map(v=>`<td>${v==null?'&ndash;':ct2(v)+' ct'}</td>`).join('');
 const mn=s=>s<5400?Math.round(s/60)+' min':(s/3600).toFixed(1)+' hours';
 $('wuHead').innerHTML=(w.run?`<p><b>${hm(w.elapsed)} / ${hm(w.duration)}</b> &nbsp; ${w.sweeps} rounds &nbsp; ${w.step<0?'waits for the next round':`${keyName(w.key)} (${w.step+1} of ${w.steps})`}</p><progress max="${w.duration}" value="${w.elapsed}" style="width:100%"></progress>`:w.armed?`<p><b>Armed.</b> It begins at the next power on and runs for ${mn(w.duration)}. Restarting or updating the firmware doesn't start it.</p>`:'')+
  `<p class="hint">Power on for ${mn(w.on)}, ${w.off==null?'time without power before that not known':w.off?'without power for '+mn(w.off)+' before that':'since then the firmware restarted'}. Now: ${wuS[w.state]}. ${w.temp==null?'No temperature sensor':w.temp.toFixed(2)+' &deg;C'+(w.temp0==null?'':', at the start '+w.temp0.toFixed(2))}.</p>${w.note&&w.note!='Finished'?`<p class="bad">${w.note}</p>`:''}`+
  (w.c4?`<table><tr class="hint"><td>${w.run?'':'last test'}</td><td>VCO 1</td><td>VCO 2</td></tr><tr><td>C4 at the start, raw</td>${pm(w.first)}</tr><tr><td>C4 ${w.run?'now':'at the end'}, raw</td>${pm(w.c4)}</tr><tr><td>Per octave ${w.run?'now':'at the end'}, raw</td>${pm(w.scale)}</tr><tr><td>Corrected notes are off by (RMS)</td>${pm(w.rms).replace(/\+/g,'')}</tr></table>`:'');
 if(wuForm===f&&$('wuBtns'))return;wuForm=f;const day=s=>new Date(s*1000).toLocaleString();
 $('wuOut').innerHTML=`${w.run?'':`<div class="row">for <input id="wuM" type="number" min="5" max="1440" value="${w.duration/60}" style="width:76px"> min &nbsp; every <input id="wuI" type="number" min="10" max="3600" value="${w.interval}" style="width:76px"> s</div>`}
  <div class="btns" id="wuBtns">${w.run?'<button class="bad" onclick="wuDo(\'stop\')">Stop</button>':`${w.armed?'<button onclick="wuDo(\'disarm\')">Disarm</button>':'<button class="pri" onclick="wuDo(\'arm\')">Arm for the next power on</button>'}<button onclick="wuDo('start')">Start now</button>`}<button onclick="openOct(5)">Open on the module</button></div>
  ${w.sessions.length?`<div class="row"><select id="wuS" onchange="wuL()">${[...w.sessions].reverse().map(s=>`<option value="${s}">${day(s)}</option>`).join('')}</select><a id="wuA"><button>&#8595; Measurements</button></a>${w.sd?'<a id="wuT"><button>&#8595; Temperature per second</button></a>':''}<button class="bad" onclick="confirm('Delete this warm-up test?')&&wuDo('delete&session='+$('wuS').value)">Delete</button></div>`:''}${w.sd?'':'<p class="hint">No SD card: the test itself fits on the flash, but the temperature of every second is not kept.</p>'}`;wuL();}
function wuL(){const s=$('wuS');if(!s)return;$('wuA').href='/warmup.csv?session='+s.value;if($('wuT'))$('wuT').href='/temperature.csv?session='+s.value;}
async function wuDo(q){const m=$('wuM'),r=await fetch('/api/warmup?do='+q+(m?`&minutes=${+m.value||60}&interval=${+$('wuI').value||30}`:''),{method:'POST'});if(!r.ok)return toast(await r.text());OD.warm=await r.json();drawWu();}
// v3.64 the three-point test (adaptive.h) and the calculated plans (adaptsim.h). AD = one part of one test
let AD=null,adT=0,adPart=0,adSet=0,adForm='',adRes='';
function adCard(){return `<div class="card" id="adCard" style="grid-column:1/-1"><h3>Adaptive VCO</h3><p>Does a cold oscillator play in tune within ten minutes, with three notes? C4 says how far it is off, C2 and C6 say what is wrong with the octaves. Every note is really measured three times: <b>raw</b>, with the <b>current</b> correction, and <b>adaptive</b> (the current one plus what C2 and C6 said a round earlier). One round takes about 50 seconds. What you play does not change.</p><p class="hint"><b>Patch it:</b> V/oct to the oscillators, their sound straight to IN L and R. SW3 at &minus;5..+5 V. Arm it, switch the power off for a few hours, and at the next power on it begins by itself, before the WiFi is there.</p><div id="adHead"></div><div id="adOut"></div><div id="adRes"></div></div>`;}
async function adGet(){clearTimeout(adT);if(location.hash!='#tools')return;if(!document.hidden)try{AD=await (await fetch(`/api/adaptive?part=${adPart}&session=${adSet}`)).json();drawAd();}catch(e){}if(document.hidden||AD&&(AD.run||AD.busy))adT=setTimeout(adGet,AD&&AD.busy?2000:5000);}
async function adDo(q){const m=$('adM');if(m)q+=`&minutes=${+m.value||90}&every=${$('adE').value}&bracket=${$('adB').value}&last88=${+$('ad8').checked}`;const own=/^(delete|plans)/.test(q);if(!own||q=='delete')adSet=0;const r=await fetch(`/api/adaptive?part=${adPart}&session=${own?AD.session:0}&do=${q}`,{method:'POST'});if(!r.ok)return toast(await r.text());AD=await r.json();if(q=='delete')return adGet();drawAd();clearTimeout(adT);if(AD.run||AD.busy)adT=setTimeout(adGet,2000);}
function drawAd(){const a=AD;if(!a||!$('adOut'))return;const n2=v=>moN(v,2),two=(n,f)=>`<tr><td>${n}</td><td>${f(0)}</td><td>${f(1)}</td></tr>`,mn=s=>s<5400?Math.round(s/60)+' min':(s/3600).toFixed(1)+' hours',W=['raw','current','adaptive'];
 $('adHead').innerHTML=(a.run?`<p><b>${hm(a.elapsed)}</b>, about ${mn(a.left)} to go &nbsp; ${a.last?`all keys at the end, ${a.step+1} of ${a.steps}`:a.sweeps+' rounds'} &nbsp; ${a.step<0?'':keyName(a.key)+' '+W[a.way]}</p><progress max="${a.elapsed+a.left}" value="${a.elapsed}" style="width:100%"></progress>`:a.armed?`<p><b>Armed.</b> It begins at the next power on and runs for ${mn(a.duration)}. Restarting or updating the firmware doesn't start it.</p>`:'')+
  `<p class="hint">Now: ${wuS[a.state]}, ${a.temp==null?'no temperature sensor':a.temp.toFixed(2)+' &deg;C'+(a.temp0==null?'':', at the start '+a.temp0.toFixed(2))}. ${a.sd?'Saves to the SD card.':'No SD card: it saves to the flash, without the temperature of every second.'}</p>${a.note&&a.note!='Finished'?`<p class="bad">${a.note}</p>`:''}`+
  (a.run&&a.sweeps?`<table id="adLive"><tr class="hint"><td>last round, measured</td><td>VCO 1</td><td>VCO 2</td></tr>${a.last?'':two('Raw, RMS',o=>n2(a.rms[o][0])+' ct')}${two('Current, RMS',o=>n2(a.rms[o][1])+' ct')}${two('<b>Adaptive, RMS</b>',o=>`<b>${n2(a.rms[o][2])} ct</b>`)}${two('Per octave, found',o=>a.scale[o]==null?'not yet':ct2(a.scale[o])+' ct')}${two('Measured',o=>a.age[o]==null?'&ndash;':a.age[o]+' s ago'+(a.ok[o]?'':' <span class="bad">the last C2 or C6 failed</span>'))}</table>`:'');
 const f=[a.run,a.armed].join();if(adForm!==f||!$('adBtns')){adForm=f;$('adOut').innerHTML=`${a.run?'':`<div class="row">for <input id="adM" type="number" min="5" max="1440" value="${a.duration/60}" style="width:76px"> min <label><input type="checkbox" id="ad8" style="width:auto"${a.last88?' checked':''}> all 88 keys at the end (6 min)</label></div>
  <details><summary>More</summary><div class="row">New scale from C2 and C6 <select id="adE">${[[0,'every round'],[120,'every 2 min'],[300,'every 5 min'],[600,'every 10 min'],[900,'every 15 min'],[1800,'every 30 min']].map(e=>`<option value="${e[0]}"${e[0]==a.every?' selected':''}>${e[1]}</option>`).join('')}</select></div><div class="row">C4 moves between C2 and C6 <select id="adB"><option value="0">ignore that, as in the simulation</option><option value="1"${a.bracket?' selected':''}>take that off (bracketed)</option></select></div></details>`}
  <div class="btns" id="adBtns">${a.run?'<button class="bad" onclick="adDo(\'stop\')">Stop</button>':`${a.armed?'<button onclick="adDo(\'disarm\')">Disarm</button>':'<button class="pri" onclick="adDo(\'arm\')">Arm for the next power on</button>'}<button onclick="adDo('start')">Start now</button>`}<button onclick="openOct(6)">Open on the module</button></div>`;}
 if(!a.sessions.length)return $('adRes').innerHTML='';const s=a.session,c=(x,b)=>`<td>${b?'<b>':''}${x}${b?'</b>':''}</td>`,since=v=>v==null?'not yet':mn(v)=='0 min'?'at once':mn(v);
 let h=`<div class="row"><select id="adS" onchange="adSet=+this.value;adGet()">${[...a.sessions].reverse().map(v=>`<option value="${v}"${v==s?' selected':''}>${moDay(v)}</option>`).join('')}</select><a href="/adaptive.csv?session=${s}"><button>&#8595; Measurements</button></a>${a.sd?`<a href="/temperature.csv?session=${s}"><button>&#8595; Temperature per second</button></a>`:''}${a.run&&a.now==s?'':`<button class="bad" onclick="confirm('Delete this test?')&&adDo('delete')">Delete</button>`}</div>`;
 const seg=`<div class="seg" id="adP">${a.parts.map((p,i)=>`<span class="${i==adPart?'on':''}" onclick="adPart=${i};adGet()">${p}</span>`).join('')}</div>`;
 if(a.meas||a.plans)h+=seg;
 if(a.meas)h+=`<h3>Measured</h3><div style="overflow-x:auto"><table id="adMeas"><tr class="hint"><td>cents</td><td>RMS</td><td>Mean</td><td>P95</td><td>Max</td><td>in &plusmn;1</td><td>&plusmn;2</td><td>&plusmn;5</td><td>&plusmn;10</td><td>Notes</td><td>Failed</td><td>First in &plusmn;5</td><td>Stays there from</td></tr>${a.meas.map((v,o)=>v.map((m,w)=>`<tr>${c(`VCO ${o+1} ${W[w]}`,w==2)}${c(n2(m[0]),w==2)}${c(m[1]==null?'&ndash;':ct2(m[1]))}${c(moN(m[3]))}${c(n2(m[2]))}${m.slice(4,8).map(p=>c(p==null?'&ndash;':moN(p)+'%')).join('')}${c(m[8])}${c(m[9])}${c(since(m[10]))}${c(since(m[11]))}</tr>`).join('')).join('')}</table></div><p class="hint">Only C1, C3, C5, C7 and C8 count (at the end every key but C2, C4 and C6), because the correction never saw those. The last two columns are about the whole test.</p>`;
 h+=`<h3>Calculated, not measured</h3><p class="hint">What if nobody measures any more while you play? This goes through the same notes again with other plans. "+ warm-up" needs a thermal profile (the card below) that learned from two cold starts, and not from this test.</p><div class="btns">${a.busy?`<button class="bad" onclick="adDo('cancel')">Stop</button>`:`<button class="pri" onclick="adDo('plans')">Calculate</button>${a.plans?`<a href="/adaptive_models.csv?session=${s}"><button>&#8595; Every note (CSV)</button></a>`:''}`}</div>${a.busy||a.failed?`<p class="${a.failed&&!a.busy?'bad':'hint'}" id="adMsg">${a.text}</p>`:''}`;
 if(a.plans){const cell=p=>p?`<td>${n2(p[0])}</td><td>${moN(p[1])}</td><td>${moN(p[2])}</td><td>${moN(p[3])}%</td>`:'<td>&ndash;</td><td></td><td></td><td></td>';
  h+=`<div style="overflow-x:auto"><table id="adPlans"><tr class="hint"><td></td><td colspan="4">VCO 1</td><td colspan="4">VCO 2</td></tr><tr class="hint"><td></td>${'<td>RMS</td><td>P95</td><td>Max</td><td>in &plusmn;5</td>'.repeat(2)}</tr>${a.plans.filter(p=>a.warm[0]||a.warm[1]||!p[0].includes('+ warm-up')).map(p=>`<tr><td>${p[0]}</td>${cell(p[1])}${cell(p[2])}</tr>`).join('')}</table></div><p class="hint">${a.own[0]&&a.own[1]?'The temperature counts with the thermal profiles in use.':'Without a thermal profile that fits, the pitch does not follow the temperature.'}${a.warm[0]&&a.warm[1]?'':' The plans with the warm-up are not available for this test.'} The calculated current and adaptive ones are ${a.check.map(n2).join(', ')} ct (RMS) away from the measured ones.</p>`;}
 if(adRes!==h||!$('adRes').innerHTML)$('adRes').innerHTML=adRes=h;}
// v3.63 the models (models.h) and the thermal profile of each oscillator. MD = all of it
const moDay=s=>new Date(s*1000).toLocaleString([],{dateStyle:'medium',timeStyle:'short'});
let MD=null,moT=0,moSet=null,moPart=0;
function moCard(){return `<div class="card" style="grid-column:1/-1"><h3>Model comparison and thermal profiles</h3><p>Would it stay in tune if nobody measures while you play? This takes the notes of an A/B test or a warm-up test, and calculates what other corrections would have done with them. <b>Playback</b> is the one that counts: one C4 at the start, and after that only the temperature. Nothing here changes what you play.</p><div id="moOut"></div></div>`;}
async function moGet(){clearTimeout(moT);if(location.hash!='#tools')return;try{MD=await (await fetch('/api/models')).json();drawMo();}catch(e){}if(MD&&MD.busy)moT=setTimeout(moGet,2000);}
async function moDo(q,body){const r=await fetch('/api/models?'+q,{method:'POST',headers:{'Content-Type':'text/plain'},body:body||''});if(!r.ok)return toast(await r.text());MD=await r.json();drawMo();if(MD.busy){clearTimeout(moT);moT=setTimeout(moGet,1500);}}
const moN=(v,d=1)=>v==null?'&ndash;':v.toFixed(d);
function drawMo(){const m=MD,out=$('moOut');if(!m||!out)return;const all=[...m.warm.map(s=>[s,'warm-up']),...(m.adp||[]).map(s=>[s,'three-point']),...m.ab.map(s=>[s,'A/B'])].sort((a,b)=>b[0]-a[0]);
 if(!all.length)return out.innerHTML='<p class="hint">There is no A/B test and no warm-up test yet. Do one of those first.</p>';
 if(!moSet||!all.some(a=>a[0]==moSet))moSet=(m.table&&m.table.session)||all[0][0];
 const t=m.table,opt=all.map(a=>`<option value="${a[0]}"${a[0]==moSet?' selected':''}>${moDay(a[0])} (${a[1]})</option>`).join(''),fresh=m.prof.some(p=>p[2]);
 let h=`<div class="row"><select id="moS" onchange="moSet=+this.value;drawMo()">${opt}</select>${m.busy?'<button class="bad" onclick="moDo(\'do=stop\')">Stop</button>':`<button class="pri" onclick="moDo('do=compare&session='+moSet)">Compare</button>${fresh?'<button onclick="moDo(\'do=compare&fresh=1&session=\'+moSet)">Compare with the new profiles</button>':''}<a href="/models.csv?session=${moSet}"><button>&#8595; Every note (CSV)</button></a>`}</div>${m.text?`<p class="${m.failed?'bad':'hint'}" id="moMsg">${m.text}${m.busy?' ...':''}</p>`:''}`;
 if(t){const cell=c=>c?`<td>${moN(c[0],2)}</td><td>${moN(c[1])}</td><td>${moN(c[2])}</td><td>${moN(c[3])}%</td>`:'<td>&ndash;</td><td></td><td></td><td></td>';
  h+=`<p><b>${moDay(t.session)}</b>, ${t.fresh?'with the new profiles':t.own[0]||t.own[1]?'with the profiles in use':'without a profile: nothing learned yet'}. Errors in cents.</p><div class="seg" id="moP">${m.parts.map((p,i)=>`<span class="${i==moPart?'on':''}" onclick="moPart=${i};drawMo()">${p}</span>`).join('')}</div>
  <div style="overflow-x:auto"><table id="moTab"><tr class="hint"><td></td><td colspan="4">VCO 1</td><td colspan="4">VCO 2</td></tr><tr class="hint"><td></td>${'<td>RMS</td><td>P95</td><td>Max</td><td>in &plusmn;5</td>'.repeat(2)}</tr>${m.models.map((n,i)=>`<tr${i==6?' style="font-weight:700"':''}><td>${n}</td>${cell(t.cells[0][moPart][i])}${cell(t.cells[1][moPart][i])}</tr>`).join('')}</table></div>
  <p class="hint">Raw and "Current, measured" were really measured, the others are calculated. How well that goes: the calculated current one is ${moN(t.check[0],2)} and ${moN(t.check[1],2)} ct (RMS) away from the measured one.</p>`;}
 h+=`<h3>Thermal profiles</h3>`+m.prof.map((p,o)=>{const col=[p[0],p[2]],on=col.map((c,i)=>c&&[i?'New':'In use',c]).filter(Boolean),row=(n,f)=>`<tr><td class="hint">${n}</td>${on.map(c=>`<td>${f(c[1])}</td>`).join('')}</tr>`;
  return `<p><b>VCO ${o+1}</b></p>`+(on.length?`<table>${row('',c=>c==p[0]?'<b>In use for the comparison</b>':'<b>New</b>')}${row('Profile',c=>c.id+(c.why?` <span class="bad">${c.why}</span>`:c.valid?'':' <span class="bad">not checked</span>'))}${row('Learned from',c=>`${c.tests} test${c.tests==1?'':'s'}, ${c.cold} cold start${c.cold==1?'':'s'}, ${moN(c.lo)} to ${moN(c.hi)} &deg;C`)}${row('Pitch',c=>ct2(c.pitch)+' ct per &deg;C')}${row('Octaves',c=>ct2(c.scale)+' ct per octave per &deg;C')}${row('Follows the sensor',c=>c.heat||c.cool?`getting warmer ${c.heat} s, colder ${c.cool} s`:'at once')}${row('Warm-up',c=>c.wp||c.ws?`${ct2(c.wp)} ct (${c.wpt} s), ${ct2(c.ws)} ct per octave (${c.wst} s)`:'not known')}${row('Playback, in the check',c=>c.rms==null?'&ndash;':`RMS ${moN(c.rms,2)}, max ${moN(c.max)} ct, ${moN(c.in5)}% in &plusmn;5 ct`)}</table>`:'<p class="hint">None yet.</p>')+
  `<div class="btns">${p[2]?`<button class="pri" onclick="moDo('do=use&osc=${o+1}')">Use the new one</button><button onclick="moDo('do=forget&osc=${o+1}')">Throw it away</button><a href="/profile.txt?slot=2&osc=${o+1}"><button>&#8595; New</button></a>`:''}${p[0]?`<a href="/profile.txt?osc=${o+1}"><button>&#8595; In use</button></a>`:''}${p[1]?`<button onclick="moDo('do=back&osc=${o+1}')">Back to the one before</button>`:''}</div>`;}).join('');
 if(m.kinds)h+=`<p class="hint">The last learning, playback in the check: ${m.kinds.map((k,o)=>`VCO ${o+1}: `+k.cells.map((c,i)=>`${i==k.best?'<b>':''}${m.kindnames[i]} ${c?moN(c[0],2):'&ndash;'} ct${i==k.best?'</b>':''}`).join(', ')).join('. ')}. The simplest one that is good enough wins.</p>`;
 h+=`<details id="moL"${out.querySelector('#moL[open]')?' open':''}><summary>Learn new profiles</summary><p class="hint">Choose the tests to learn from, and another one for the check. At least one test with a cold start shows the warm-up. All of them need the same calibration table and scale trim.</p>${all.map(a=>`<label style="display:block"><input type="checkbox" class="moC" value="${a[0]}" style="width:auto"${moTrain.has(a[0])?' checked':''} onchange="this.checked?moTrain.add(${a[0]}):moTrain.delete(${a[0]})"> ${moDay(a[0])} (${a[1]})</label>`).join('')}<div class="row"><span>Check with</span><select id="moK" onchange="moCheck=+this.value">${all.map(a=>`<option value="${a[0]}"${a[0]==moCheck?' selected':''}>${moDay(a[0])} (${a[1]})</option>`).join('')}</select>${m.busy?'':'<button class="pri" onclick="moDo(\'do=learn&train=\'+[...moTrain].join()+\'&check=\'+$(\'moK\').value)">Learn</button>'}</div></details>
 <div class="btns"><button onclick="$('moF').click()">Import a profile</button><input type="file" id="moF" accept=".txt" style="display:none" onchange="moImport(this)"></div>`;
 out.innerHTML=h;}
let moTrain=new Set(),moCheck=0;
async function moImport(e){const f=e.files[0];e.value='';if(f)await moDo('name=x',await f.text());}
function drawTh(){drawQc();drawWu();const o=OD,t=o.th;if(!t||!$('thOut'))return;const run=o.state==2,mine=run&&o.ab,f=[o.state,o.ab,t.id,t.old].join();
 if(thForm!==f||!$('thHead')){thForm=f;const op=(l,v)=>l.map((n,i)=>`<option value="${i}"${i==v?' selected':''}>${n}</option>`).join('');
  $('thOut').innerHTML=`<div id="thHead"></div>${run?'':`<div class="row">every <input id="thI" type="number" min="4" max="60" value="${o.ab?o.interval/60:10}" style="width:64px"> min &nbsp; for <input id="thH" type="number" min="0" max="336" value="${o.ab?o.duration/3600:48}" style="width:64px"> hours <span class="hint">0 = until you stop it</span> &nbsp; calculation <select id="thC" onchange="thSet('calc='+this.value)">${op(['plain formula','exact','in turns'],t.calc)}</select></div>
  <p class="hint"><b>Exact</b> uses the same table, but looks the error up at the voltage the jack really gets. That only matters when it is several degrees colder or warmer. <b>In turns</b> does four sweeps with one and four with the other, so one test compares both.</p>`}
  <div class="btns">${run?'':'<button onclick="octDo(\'tune\')">Tune both to C4 at 0 V</button><button class="pri" onclick="thStart()">Start the A/B test</button>'}${mine||o.state==1?'<button class="bad" onclick="octStop()">Stop</button>':''}<button onclick="openOct(3)">Open on the module</button><a href="/multioctave.csv?session=${o.valid[o.valid.length-1]}" class="thDl"><button>&#8595; All measurements</button></a><a href="/multioctave.csv?summary=1&session=${o.valid[o.valid.length-1]}" class="thDl"><button>&#8595; Summary</button></a><button class="thDl" onclick="thGraph()">Graphs</button></div><div id="thTab"></div>
  <details style="margin-top:12px"><summary class="hint">Table and settings</summary><p>In use: <b>${t.id}</b>. Made at ${t.ref} &deg;C, measured from ${t.range[0]} to ${t.range[1]} &deg;C. Scale: ${t.scale[0]} and ${t.scale[1]} ct per octave per &deg;C.${mine?' A test that runs keeps the table and the settings it began with.':''}</p>
  <div class="btns"><button onclick="$('thF').click()">Import a CSV</button><input type="file" id="thF" accept=".csv,text/csv" style="display:none" onchange="thImport(this)"><a href="/thermal.csv"><button>&#8595; This table</button></a>${t.old?'<button onclick="thSet(\'do=restore\')">Back to the one before</button>':''}<button onclick="thSet('do=factory')">The built-in table</button></div>
  <div class="row">Smooth the temperature over <input type="number" min="0" max="3600" value="${t.tau}" style="width:76px" onchange="thSet('tau='+(+this.value||0))"> s &nbsp; never correct more than <input type="number" min="10" max="1200" value="${t.limit}" style="width:76px" onchange="thSet('limit='+(+this.value||600))"> ct</div>
  <div class="row"><label><input type="checkbox" style="width:auto;min-width:0"${t.beyond?' checked':''} onchange="thSet('beyond='+ +this.checked)"> Also calculate outside the measured temperatures (off: stay at the edge, marked in the file)</label></div>
  <div class="row"><label><input type="checkbox" style="width:auto;min-width:0"${t.play?' checked':''} onchange="thSet('play='+ +this.checked)"> Also correct while playing (MIDI and sequencers), instead of the table from the piano sweep</label></div></details>`;}
 for(const e of document.querySelectorAll('.thDl'))e.style.display=o.valid.length?'':'none';
 const step=t.check?'checks C4':o.step>=0?`${keyName(o.key)} ${o.down?'going down':'going up'}, ${t.comp?'corrected':'raw'} (${o.step+1} of ${o.steps})`:'next in '+Math.floor(o.next/60)+':'+String(o.next%60).padStart(2,'0');
 $('thHead').innerHTML=(mine?`<p><b>${hm(o.elapsed)}${o.duration?' / '+hm(o.duration):''}</b> &nbsp; sweep ${o.done}${o.planned?' / '+o.planned:''} &nbsp; ${step}${o.missed?` &nbsp; <span class="bad">${o.missed} skipped</span>`:''}</p>`:run?'<p class="hint">Another drift test is running, see below.</p>':'')+
  `<p>${t.temp==null?'<span class="bad">No temperature sensor</span>':`${t.temp.toFixed(2)} &deg;C, ${ct2(t.temp-t.ref)} from the table${t.trend?', '+t.trend:''}${t.out?' &nbsp; <b>outside the measured range</b>':''}`}</p>${o.ab&&o.note?`<p class="bad">${o.note}</p>`:''}`;
 const tr=(n,a,u=' ct')=>a?`<tr><td>${n}</td>${a.map(v=>`<td>${v==null?'&ndash;':v+u}</td>`).join('')}</tr>`:'';
 $('thTab').innerHTML=o.ab&&(t.raw||t.c4raw)?`<div style="overflow-x:auto"><table><tr class="hint"><td>last sweep</td><td>VCO 1</td><td>VCO 2</td></tr>${tr('Raw error (RMS)',t.raw)}${tr('Corrected error (RMS)',t.rms)}${tr('95 % of the keys within',t.p95)}${tr('Largest error',t.max)}${tr('Better by',t.better,' %')}${tr('Better than only keeping C4 in tune',t.betterc4,' %')}${tr('C2 to C7, raw',t.span0)}${tr('C2 to C7, corrected',t.span1)}${tr('C4 now, raw',t.c4raw)}${tr('C4 now, corrected',t.c4comp)}<tr><td>Good pairs in this test</td>${[0,1].map(i=>`<td>${o.good[i]} of ${o.good[i]+o.bad[i]}</td>`).join('')}</tr></table></div><p class="hint">${o.took?'One sweep takes '+Math.floor(o.took/60)+':'+String(o.took%60).padStart(2,'0')+'. ':''}Saved: ${(o.kb/1024).toFixed(1)} MB on the ${o.sd?'SD card':'flash'}.</p>`:'';}
const thStart=()=>octDo(`start&keys=2&interval=${+$('thI').value||10}&hours=${+$('thH').value||0}`);
async function thPost(q,body){const r=await fetch('/api/thermal?'+q,{method:'POST',headers:{'Content-Type':'text/plain'},body:body||''});if(!r.ok)return toast(await r.text());const wasOpen=$('thOut').querySelector('details[open]');OD.th=await r.json();thForm='';drawTh();const d=$('thOut').querySelector('details');if(d&&wasOpen)d.open=true;if([1,3].includes(OD.th.q.phase)){clearTimeout(monT);monT=setTimeout(monPoll,1000);}return 1;}
const thSet=q=>thPost(q);
async function thImport(e){const f=e.files[0];e.value='';if(f&&await thPost('name='+encodeURIComponent(f.name.replace(/\.csv$/i,'').slice(0,23)),await f.text()))toast('This table is in use now');}
async function thGraph(){const s=OD.valid[OD.valid.length-1];$('octSes').value=s;octLinks();await graphLoad();$('octG').scrollIntoView({behavior:'smooth'});}
let octForm='';
function drawDrift(){if(!OD||!$('octOut'))return;drawTh();const o=OD,run=o.state==2;
 // The settings are only drawn again when the state changes, so typing isn't disturbed
 if(octForm!==''+o.state||!$('octHead')){octForm=''+o.state;$('octOut').innerHTML=(run?'':`<div class="row"><select id="octK" onchange="octKind()"><option value="0">6 notes, C2 to C7</option><option value="1"${o.keys?' selected':''}>all 88 keys, A0 to C8</option></select> &nbsp; every <input id="octI" type="number" min="1" max="60" value="${o.interval/60}" style="width:64px"> min &nbsp; for <input id="octH" type="number" min="0" max="336" value="${o.duration/3600}" style="width:64px"> hours <span class="hint">0 = until you stop it</span> &nbsp; settle <input id="octS" type="number" min="250" max="5000" step="250" value="${o.settle}" style="width:76px"> ms</div>`)+
  `<div id="octHead"></div><div class="btns">${o.state==0?'<button onclick="octDo(\'tune\')">Tune both to C4 at 0 V</button>':''}${run?'':`<button class="pri" id="octGo" onclick="octStart()">Start: ${o.keys?'all 88 keys':'6 notes'}</button>`}${o.state?`<button class="bad" onclick="octStop()">Stop</button>`:''}<button onclick="openOct()">Open on the module</button></div><div id="octTab"></div>
  <div class="row"><select id="octSes" onchange="octLinks()"></select><a id="octRaw"><button>&#8595; All measurements</button></a><a id="octSum"><button>&#8595; Summary</button></a><button class="pri" onclick="graphLoad()">Graphs</button><button class="bad" onclick="octDel()">Delete this test</button></div><div id="octG"></div>`;graphDraw();}
 const now=o.now.map((c,i)=>`VCO ${i+1} <b>${c==null?'no signal':Math.abs(c)<100?ct2(c)+' ct':(c/1200).toFixed(2)+' octaves'}</b>`).join(' &nbsp; ');
 $('octHead').innerHTML=(run?`<p><b>${hm(o.elapsed)}${o.duration?' / '+hm(o.duration):''}</b> ${o.duration?'('+hm(Math.max(0,o.duration-o.elapsed))+' to go)':''} &nbsp; ${o.done}${o.planned?' / '+o.planned:''} sweeps${o.failed?`, <span class="bad">${o.failed} with a bad measurement</span>`:''} &nbsp; ${o.step>=0?'measures '+(o.keys?keyName(o.key)+(o.down?' going down, ':' going up, ')+(o.step+1)+' of '+o.steps:OCTN[o.step]):'next in '+Math.floor(o.next/60)+':'+String(o.next%60).padStart(2,'0')}</p>`:o.state==1?`<p>Both jacks give 0 V: turn the oscillators to C4. &nbsp; ${now}</p>`:'')+
  `<p class="hint">${o.temp==null?'no temperature sensor':o.temp.toFixed(2)+' &deg;C, '+o.rh+' %'}${run&&o.step<0?' &nbsp; at C4 now: '+now:''}</p>${o.note?`<p class="bad">${o.note}</p>`:''}`;
 $('octTab').innerHTML=o.ab?'':o.keys&&(run||o.done)?octKeys(o):o.osc.length?`<p class="hint">Last sweep, in cents. Drift = since the first good sweep, tracking = the same without the shift of C4.</p><div style="overflow-x:auto"><table><tr class="hint"><td></td>${[1,2].map(n=>`<td>VCO ${n} Hz</td><td>error</td><td>drift</td><td>tracking</td>`).join('')}</tr>${[1,2,3,4,5,6].map(i=>`<tr><td><b>${OCTN[i]}</b></td>${o.osc.map(v=>{const m=v.notes[i],c=m[5]?'':' class="bad"';return `<td${c}>${m[0]==null?'no signal':m[0].toFixed(3)}</td><td${c}>${ct2(m[1])}</td><td${c}>${ct2(m[2])}</td><td${c}>${ct2(m[3])}</td>`;}).join('')}</tr>`).join('')}</table>
  <table><tr class="hint"><td>octave is off by</td><td>C2-C3</td><td>C3-C4</td><td>C4-C5</td><td>C5-C6</td><td>C6-C7</td><td>all five</td><td>drift of that</td></tr>${o.osc.map((v,i)=>`<tr><td>VCO ${i+1}</td>${v.octaves.map(x=>`<td>${ct2(x)}</td>`).join('')}<td>${ct2(v.span)}</td><td>${ct2(v.spandrift)}</td></tr>`).join('')}</table></div>`:'';
 const sel=$('octSes'),ids=o.sessions.join();if(sel.dataset.ids!==ids){sel.dataset.ids=ids;sel.innerHTML=[...o.sessions].reverse().map(s=>`<option value="${s}">${o.valid.includes(s)?'thermal A/B':o.full.includes(s)?'88 keys':'6 notes'}, ${new Date(s*1000).toLocaleString()}</option>`).join('')+(o.sessions.length-o.full.length>1?'<option value="all">all tests with 6 notes</option>':'')+(o.full.length-o.valid.length>1?'<option value="allkeys">all tests with 88 keys</option>':'')+(o.valid.length>1?'<option value="allab">all thermal A/B tests</option>':'');}
 sel.parentNode.style.display=o.sessions.length?'':'none';octLinks();if(run&&GD&&GD.s==o.session&&o.done>GD.done&&o.step<0)graphMore();}
function octLinks(){const s=$('octSes').value;$('octRaw').href='/multioctave.csv?session='+s;$('octSum').href='/multioctave.csv?summary=1&session='+s;}
// ---- graphs of a drift test. GD = the data: s = session, done = sweeps when loaded, keys = MIDI notes,
// w = the sweeps: {id,t,temp,down,o:[{c4,rel:[..]},{..}]}. Cents, null = no good measurement.
let GD=null,GV='err',GO=0,GH=[],GB=false;
const GVS=[['err','Error per key, last sweep'],['oct','Width of the octaves, last sweep'],['semi','Width of the semitones, average'],['updown','Going up compared with going down'],['perc','Change per degree, per key'],['heat','Heatmap: key and temperature'],
 ['pitch','Over time: drift of each C'],['track','Over time: the same, without C4'],['width','Over time: width of the octaves'],['span','Over time: C2 to C7 together'],['scat','C2 to C7 against temperature'],['tab','Numbers per key']];
const GAB=[['ab','Raw and corrected, last sweep'],['abrms','Raw and corrected over time'],['abtemp','What is left, against temperature']];let GW=0;  // GW = which set the other graphs use: 0 raw, 1 corrected
function graphAdd(txt,way){if(way)return GD.c=graphRows(txt,GD.c);GD.w=GD.r=graphRows(txt,GD.r);if(GD.ab&&GW)GD.w=GD.c;}
function graphRows(txt,W){const l=txt.trim().split('\n');const k=l.shift()=='1';if(!GD.keys.length)GD.keys=k?Array.from({length:88},(_,i)=>21+i):[36,48,60,72,84,96];
 for(const x of l){const v=x.split(',').map(a=>a===''?null:+a);let w=W[W.length-1];if(!w||w.id!=v[0]||w.o[v[4]])W.push(w={id:v[0],t:v[1],temp:v[2],down:v[3],o:[]});w.o[v[4]]={c4:v[5],rel:v.slice(6)};}
 return W.filter(w=>w.o[0]&&w.o[1]);}
async function graphLoad(){const s=$('octSes').value;if(s[0]=='a')return toast('Choose one test');if(GB)return;GB=true;$('octG').innerHTML='<p class="hint">Reading the test, a long one takes a while...</p>';
 try{const ab=OD.valid.includes(+s),t=[];for(const y of ab?[1,0]:[0]){const r=await fetch(`/api/octdrift/graph?session=${s}&way=${y}`);if(!r.ok)throw 0;t[y]=await r.text();}GD={s:+s,ab,done:OD.done,keys:[],w:[],r:[],c:[]};if(ab){graphAdd(t[1],1);GV='ab';}graphAdd(t[0],0);}catch(e){GD=null;toast('Could not read this test');}GB=false;graphDraw();}
async function graphMore(){if(GB||document.hidden)return;GB=true;const g=GD;try{const d=OD.done;for(const y of g.ab?[1,0]:[0]){const W=y?g.c:g.r,n=W.length?W[W.length-1].id+1:0,r=await fetch(`/api/octdrift/graph?session=${g.s}&way=${y}&from=${n}`);if(!r.ok)throw 0;const t=await r.text();if(GD!=g)break;graphAdd(t,y);}if(GD==g){g.done=d;graphDraw();}}catch(e){}GB=false;}
const avg=a=>a.length?a.reduce((x,y)=>x+y,0)/a.length:null,isN=v=>v!=null&&isFinite(v),sub=(a,b)=>isN(a)&&isN(b)?a-b:null;
// Straight line through points [x,y]: slope, start, and r (how well it fits, 1 = perfect)
function fitLine(p){p=p.filter(q=>isN(q[0])&&isN(q[1]));const n=p.length;if(n<3)return null;const mx=avg(p.map(q=>q[0])),my=avg(p.map(q=>q[1]));let xx=0,xy=0,yy=0;for(const[x,y]of p)xx+=(x-mx)**2,xy+=(x-mx)*(y-my),yy+=(y-my)**2;return xx>0?{k:xy/xx,c:my-xy/xx*mx,r:yy>0?xy/Math.sqrt(xx*yy):0}:null;}
const relOf=(w,o,m)=>w.o[o].rel[GD.keys.indexOf(m)],absOf=(w,o,m)=>{const r=relOf(w,o,m),c=w.o[o].c4;return isN(r)&&isN(c)?r+c:null;};
const firstOf=f=>{for(const w of GD.w){const v=f(w);if(isN(v))return v;}return null;};
// The temperature must have moved a bit, or a slope means nothing
const tempSpan=()=>{const t=GD.w.map(w=>w.temp).filter(isN);return t.length?Math.max(...t)-Math.min(...t):0;};
function niceStep(d,n){const p=10**Math.floor(Math.log10(d/n)),f=d/n/p;return(f<=1?1:f<=2?2:f<=5?5:10)*p;}
const GVC=['var(--v1)','var(--v2)'];
// One graph as SVG. S = [{n: name, c: colour, p: [[x,y],..], dots}], o = {x: name of an x value, xt: ticks, yn: unit}
function gChart(S,o){const W=1000,H=340,L=52,R=o.ends?72:16,T=14,B=30,P=S.flatMap(s=>s.p).filter(q=>isN(q[1])&&isN(q[0]));if(!P.length)return '<p class="hint">No good measurements for this graph yet.</p>';
 let x0=Math.min(...P.map(q=>q[0])),x1=Math.max(...P.map(q=>q[0])),y0=Math.min(0,...P.map(q=>q[1])),y1=Math.max(0,...P.map(q=>q[1]));if(x1==x0)x0-=.5,x1+=.5;if(y1-y0<.5){y0-=.25;y1+=.25;}
 const st=niceStep(y1-y0,5);y0=Math.floor(y0/st)*st;y1=Math.ceil(y1/st-1e-9)*st;
 const X=v=>L+(v-x0)/(x1-x0)*(W-L-R),Y=v=>T+(y1-v)/(y1-y0)*(H-T-B);let g='';
 for(let i=0;i<=Math.round((y1-y0)/st);i++){const v=y0+i*st;g+=`<line x1="${L}" x2="${W-R}" y1="${Y(v)}" y2="${Y(v)}" stroke="${Math.abs(v)<st/9?'var(--off)':'var(--grid)'}"/><text x="${L-6}" y="${Y(v)+4}" text-anchor="end">${+v.toFixed(3)}</text>`;}
 for(const[v,n]of o.xt(x0,x1))g+=`<text x="${X(v)}" y="${H-10}" text-anchor="middle">${n}</text><line x1="${X(v)}" x2="${X(v)}" y1="${H-B}" y2="${H-B+4}" stroke="var(--off)"/>`;
 const ends=[];for(const s of S){if(s.dots)g+=s.p.filter(q=>isN(q[0])&&isN(q[1])).map(q=>`<circle cx="${X(q[0]).toFixed(1)}" cy="${Y(q[1]).toFixed(1)}" r="4" fill="${s.c}" stroke="var(--panel)" stroke-width="1"/>`).join('');
  else{let d='',up=true;for(const q of s.p){if(!isN(q[1])){up=true;continue;}d+=(up?'M':'L')+X(q[0]).toFixed(1)+' '+Y(q[1]).toFixed(1);up=false;}
   g+=`<path d="${d}" fill="none" stroke="${s.c}" stroke-width="2" stroke-linejoin="round" stroke-linecap="round"${s.dash?' stroke-dasharray="6 4"':''}/>`;const q=s.p.filter(q=>isN(q[1])).pop();if(q)ends.push({y:Y(q[1]),n:s.n,c:s.c});}}
 if(o.ends){ends.sort((a,b)=>a.y-b.y);let last=-99;for(const e of ends){const y=Math.max(e.y,last+13);last=y;}
  let over=Math.max(0,last-(H-B)),prev=-99;for(const e of ends){const y=Math.max(e.y-over,prev+13);prev=y;g+=`<line x1="${W-R+2}" x2="${W-R+12}" y1="${e.y}" y2="${y}" stroke="${e.c}" stroke-width="2"/><text x="${W-R+16}" y="${y+4}">${e.n}</text>`;}}
 GH.push({S:S.filter(s=>!s.dash),o,X,Y,x0,x1,L,R,W,H,T,B});const id=GH.length-1;
 return (S.length>1&&!o.ends?`<div class="row hint">${S.filter(s=>!s.dash).map(s=>`<span><i style="display:inline-block;width:14px;height:3px;vertical-align:middle;background:${s.c}"></i> ${s.n}</span>`).join(' &nbsp; ')}</div>`:'')+
  `<div style="position:relative"><svg viewBox="0 0 ${W} ${H}" class="gr" onpointermove="gHover(event,${id})" onpointerleave="gLeave(${id})">${g}<line id="gx${id}" y1="${T}" y2="${H-B}" stroke="var(--txt)" stroke-width="1" visibility="hidden"/></svg><div class="gtip" id="gt${id}"></div></div>`;}
function gTip(id,e,h){const t=$('gt'+id),b=t.parentNode.getBoundingClientRect(),x=e.clientX-b.left;t.innerHTML=h;t.style.display='block';t.style.left=Math.max(0,x>b.width/2?x-t.offsetWidth-14:x+14)+'px';t.style.top='14px';}
function gLeave(id){$('gt'+id).style.display='none';const l=$('gx'+id);if(l)l.setAttribute('visibility','hidden');}
function gHover(e,id){const g=GH[id],b=e.currentTarget.getBoundingClientRect(),v=g.x0+((e.clientX-b.left)/b.width*g.W-g.L)/(g.W-g.L-g.R)*(g.x1-g.x0);let best=null;
 for(const s of g.S)for(const q of s.p)if(isN(q[1])&&isN(q[0])&&(best==null||Math.abs(q[0]-v)<Math.abs(best-v)))best=q[0];if(best==null)return;
 const l=$('gx'+id);l.setAttribute('x1',g.X(best));l.setAttribute('x2',g.X(best));l.setAttribute('visibility','visible');
 gTip(id,e,`<b>${g.o.x(best)}</b>`+g.S.map(s=>{const q=s.p.find(q=>q[0]==best&&isN(q[1]));return q?`<br><i style="background:${s.c}"></i>${s.n} &nbsp; ${ct2(q[1])} ${g.o.yn}`:'';}).join(''));}
function gHeatTip(e,id){const d=e.target.dataset;if(d.t)gTip(id,e,d.t);else gLeave(id);}
const keyTicks=(a,b)=>GD.keys.filter(m=>m%12==0&&m>=a&&m<=b).map(m=>[m,keyName(m)]);
const hourTicks=(a,b)=>{const d=b-a,s=[.25,.5,1,2,4,6,12,24,48].find(s=>d/s<=10)||96,r=[];for(let v=Math.ceil(a/s)*s;v<=b;v+=s)r.push([v,v+' h']);return r;};
const tempTicks=(a,b)=>{const s=niceStep(b-a,8),r=[];for(let v=Math.ceil(a/s)*s;v<=b+1e-9;v+=s)r.push([v,+v.toFixed(2)+'&deg;']);return r;};
function graphDraw(){const el=$('octG');if(!el)return;if(!GD){el.innerHTML='';return;}GH=[];const K=GD.keys,all=K.length>6,W=GD.w,h=w=>(w.t-W[0].t)/3600,one=['heat','pitch','track','width','ab','abrms'].includes(GV),two=GAB.some(v=>v[0]==GV);
 const views=[...(GD.ab?GAB:[]),...GVS.filter(v=>all||!['semi','updown','heat'].includes(v[0]))];if(!views.some(v=>v[0]==GV))GV='err';
 let body='',say='';
 if(!W.length)body='<p class="hint">No finished sweep yet.</p>';
 else{const last=W[W.length-1],perKey={x:keyName,xt:keyTicks,yn:'ct'},both=f=>[0,1].map(o=>({n:'VCO '+(o+1),c:GVC[o],p:K.map(m=>[m,f(o,m)])})),
   cs=K.filter(m=>m%12==0),shade=i=>{const k=cs.length>1?i/(cs.length-1):1;return k<.5?`color-mix(in oklab,var(--pitch) ${45+110*k}%,var(--panel))`:`color-mix(in oklab,var(--txt) ${170*(k-.5)}%,var(--pitch))`;},
   time={x:v=>v.toFixed(1)+' h, '+(W.reduce((a,w)=>Math.abs(h(w)-v)<Math.abs(h(a)-v)?w:a).temp??'?')+' &deg;C',xt:hourTicks,yn:'ct',ends:1},warm=tempSpan()>=.5;
  const step=(o,n)=>m=>avg(W.map(w=>sub(relOf(w,o,m+n),relOf(w,o,m))).filter(isN));
  const range='<p class="hint">For this one the temperature has to change by at least 0.5 &deg;C during the test. So far: '+tempSpan().toFixed(2)+' &deg;C.</p>';
  const rms=(W,i,o)=>{const v=W[i]?K.map(m=>absOf(W[i],o,m)).filter(isN):[];return v.length?Math.sqrt(avg(v.map(x=>x*x))):null;},RC=[['raw','var(--off)',GD.r],['corrected',GVC[GO],GD.c]];
  if(GV=='ab'){say='How far each key really was from its note, without and with the correction. Both are measured.';body=gChart(RC.map(([n,c,S])=>({n,c,p:K.map(m=>[m,S.length?absOf(S[S.length-1],GO,m):null])})),perKey);}
  if(GV=='abrms'){say='The average error (RMS) of all keys, sweep by sweep.';body=gChart(RC.map(([n,c,S])=>({n,c,p:S.map((w,i)=>[h(w),rms(S,i,GO)])})),{...time,ends:0});}
  if(GV=='abtemp'){say='One dot per sweep: the average error (RMS) that is left after the correction. If the dots go up towards the cold side, the table needs new numbers there.';body=gChart([0,1].map(o=>({n:'VCO '+(o+1),c:GVC[o],dots:1,p:GD.c.map((w,i)=>[w.temp,rms(GD.c,i,o)])})),{x:v=>v+' &deg;C',xt:tempTicks,yn:'ct'});}
  if(GV=='err'){say=GD.ab&&GW?'How far each corrected key is off. A flat line at 0 is perfect.':'How far each key is off when C4 is exactly in tune. A flat line at 0 is perfect.';body=gChart(both((o,m)=>relOf(last,o,m)),perKey);}
  if(GV=='oct'){say='Each point is the octave that starts on that key. Above 0 it is too wide, below 0 too narrow.';body=gChart(both((o,m)=>sub(relOf(last,o,m+12),relOf(last,o,m))),perKey);}
  if(GV=='semi'){say='The step from each key to the next one, off from 100 ct, averaged over all sweeps. Single peaks point at the DAC or the oscillator, not at temperature.';body=gChart(both((o,m)=>step(o,1)(m)),perKey);}
  if(GV=='updown'){const pair=(o,m)=>avg(W.map((w,i)=>i&&w.down!=W[i-1].down?(w.down?-1:1)*(sub(relOf(w,o,m),relOf(W[i-1],o,m))??NaN):null).filter(isN));say='Each sweep going up minus its neighbour going down, averaged. Near 0 means the direction doesn\'t matter.';body=gChart(both((o,m)=>pair(o,m)),perKey);}
  if(GV=='perc'){say='How much each key moves when it gets one degree warmer, C4 included. A straight sloping line means one correction for the scale is enough.';body=warm?gChart(both((o,m)=>{const f=fitLine(W.map(w=>[w.temp,absOf(w,o,m)]));return f?f.k:null;}),{...perKey,yn:'ct/&deg;C'}):range;}
  if(GV=='pitch'||GV=='track'){const f=GV=='pitch'?absOf:relOf;say=GV=='pitch'?'Drift since the first sweep.':'Drift since the first sweep, with the shift of C4 taken off. This is what stays when you only correct one note.';
   body=gChart(cs.filter(m=>GV=='pitch'||m!=60).map(m=>{const b=firstOf(w=>f(w,GO,m));return{n:keyName(m),c:shade(cs.indexOf(m)),p:W.map(w=>[h(w),sub(f(w,GO,m),b)])};}),time);}
  if(GV=='width'){say='How much each octave got wider or narrower since the first sweep.';body=gChart(cs.slice(0,-1).map((m,i)=>{const f=w=>sub(relOf(w,GO,m+12),relOf(w,GO,m)),b=firstOf(f);return{n:keyName(m)+'-'+keyName(m+12),c:shade(i),p:W.map(w=>[h(w),sub(f(w),b)])};}),time);}
  const span=(w,o)=>sub(relOf(w,o,96),relOf(w,o,36)),base=[0,1].map(o=>firstOf(w=>span(w,o)));
  if(GV=='span'){say='How much the five octaves from C2 to C7 got wider or narrower since the first sweep.';body=gChart([0,1].map(o=>({n:'VCO '+(o+1),c:GVC[o],p:W.map(w=>[h(w),sub(span(w,o),base[o])])})),time);}
  if(GV=='scat'){if(!warm)body=range;else{const S=[],t=[];for(const o of[0,1]){const p=W.map(w=>[w.temp,sub(span(w,o),base[o])]).filter(q=>isN(q[0])&&isN(q[1])),f=fitLine(p);S.push({n:'VCO '+(o+1),c:GVC[o],p,dots:1});if(f){const x=p.map(q=>q[0]),a=Math.min(...x),b=Math.max(...x);S.push({n:'line VCO '+(o+1),c:GVC[o],dash:1,p:[[a,f.c+f.k*a],[b,f.c+f.k*b]]});t.push(`VCO ${o+1}: ${ct2(f.k/5)} ct per octave per &deg;C, r = ${f.r.toFixed(3)}`);}}
    say='One dot per sweep: C2 to C7, change since the first sweep. '+t.join('. ')+'.';body=gChart(S,{x:v=>v+' &deg;C',xt:tempTicks,yn:'ct'});}}
  if(GV=='heat'){if(!warm)body=range;else body=gHeat();say='Error of each key with C4 taken off, averaged per piece of the temperature range. Red = too high, blue = too low.';}
  if(GV=='tab'){say='Over the whole test, in cents, C4 included. Drift = highest minus lowest. Spread = standard deviation.';const c=(o,m)=>{const v=W.map(w=>absOf(w,o,m)).filter(isN);if(!v.length)return '<td>&ndash;</td>'.repeat(5);const a=avg(v),lo=Math.min(...v),hi=Math.max(...v),f=warm&&fitLine(W.map(w=>[w.temp,absOf(w,o,m)]));return[lo,hi].map(x=>`<td>${ct2(x)}</td>`).join('')+`<td>${(hi-lo).toFixed(2)}</td><td>${Math.sqrt(avg(v.map(x=>(x-a)**2))).toFixed(2)}</td><td>${f?ct2(f.k):'&ndash;'}</td>`;};
   body=`<div style="max-height:380px;overflow:auto"><table><tr class="hint"><td></td>${[1,2].map(n=>`<td>VCO ${n} lowest</td><td>highest</td><td>drift</td><td>spread</td><td>ct/&deg;C</td>`).join('')}</tr>${K.map(m=>`<tr><td><b>${keyName(m)}</b></td>${c(0,m)}${c(1,m)}</tr>`).join('')}</table></div>`;}}
 el.innerHTML=`<div class="row"><select id="gView" onchange="GV=this.value;graphDraw()">${views.map(v=>`<option value="${v[0]}"${v[0]==GV?' selected':''}>${v[1]}</option>`).join('')}</select>${one?`<span class="seg">${[0,1].map(o=>`<span class="${o==GO?'on':''}" onclick="GO=${o};graphDraw()">VCO ${o+1}</span>`).join('')}</span>`:''}${GD.ab&&!two?`<span class="seg">${['Raw','Corrected'].map((n,i)=>`<span class="${i==GW?'on':''}" onclick="GW=${i};GD.w=${i?'GD.c':'GD.r'};graphDraw()">${n}</span>`).join('')}</span>`:''}<span class="hint">${W.length} sweeps, ${new Date(GD.s*1000).toLocaleString()}</span></div><p class="hint">${say}</p>${body}`;}
// Keys from left to right, temperature from bottom to top
function gHeat(){const W=GD.w.filter(w=>isN(w.temp)),K=GD.keys,t=W.map(w=>w.temp),a=Math.min(...t),n=Math.min(12,Math.max(3,Math.round(tempSpan()/.25))),d=(tempSpan()||1)/n,rows=Array.from({length:n},(_,i)=>W.filter(w=>Math.min(n-1,Math.floor((w.temp-a)/d))==i));
 const V=rows.map(r=>K.map((m,i)=>avg(r.map(w=>w.o[GO].rel[i]).filter(isN)))),top=Math.max(.5,...V.flat().filter(isN).map(Math.abs)),cw=(1000-68)/K.length,ch=Math.min(34,300/n);GH.push(0);const id=GH.length-1;let g='';
 V.forEach((r,j)=>{const y=(n-1-j)*ch;g+=`<text x="54" y="${y+ch/2+4}" text-anchor="end">${(a+(j+.5)*d).toFixed(2)}&deg;</text>`;r.forEach((v,i)=>{if(isN(v))g+=`<rect x="${(60+i*cw).toFixed(1)}" y="${y}" width="${(cw-1).toFixed(1)}" height="${ch-1}" fill="color-mix(in oklab,var(--${v>0?'v1':'v2'}) ${(100*Math.abs(v)/top).toFixed(0)}%,var(--cell2))" data-t="<b>${keyName(K[i])}, ${(a+(j+.5)*d).toFixed(2)} &deg;C</b><br>${ct2(v)} ct"/>`;});});
 K.forEach((m,i)=>{if(m%12==0)g+=`<text x="${60+(i+.5)*cw}" y="${n*ch+16}" text-anchor="middle">${keyName(m)}</text>`;});
 return `<div class="row hint"><span>-${top.toFixed(1)} ct</span><i style="width:160px;height:10px;background:linear-gradient(90deg,var(--v2),var(--cell2),var(--v1))"></i><span>+${top.toFixed(1)} ct</span></div><div style="position:relative"><svg viewBox="0 0 1000 ${n*ch+24}" class="gr" onpointermove="gHeatTip(event,${id})" onpointerleave="gLeave(${id})">${g}</svg><div class="gtip" id="gt${id}"></div></div>`;}
const keyName=k=>['C','C#','D','D#','E','F','F#','G','G#','A','A#','B'][k%12]+(Math.floor(k/12)-1);
// Each test has its own usual times
function octKind(){const k=$('octK').value=='1';$('octI').value=k?10:5;$('octS').value=k?500:2000;$('octGo').textContent='Start: '+(k?'all 88 keys':'6 notes');}
// The 88 keys: how the measuring goes, and the last sweep in numbers
function octKeys(o){const pc=i=>{const n=o.good[i]+o.bad[i];return n?`${o.good[i]} of ${n} (${(100*o.good[i]/n).toFixed(1)} %)`:'&ndash;';},tr=(n,f)=>`<tr><td>${n}</td><td>${f(0)}</td><td>${f(1)}</td></tr>`;
 return `<div style="overflow-x:auto"><table><tr class="hint"><td></td><td>VCO 1</td><td>VCO 2</td></tr>${tr('Good measurements',pc)}${tr('C4, drift since the first sweep',i=>ct2(o.c4drift[i])+' ct')}${tr('Error of the last sweep (RMS, C4 = 0)',i=>ct2(o.rms[i]).replace('+','')+' ct')}${tr('Octaves are off by, on average',i=>ct2(o.peroct[i])+' ct')}</table></div>
 <p class="hint">${o.took?'One sweep takes '+Math.floor(o.took/60)+':'+String(o.took%60).padStart(2,'0')+'. ':''}${o.missed?o.missed+' sweeps were skipped. ':''}Saved: ${o.kb<1000?o.kb+' KB':(o.kb/1024).toFixed(1)+' MB'} on the ${o.sd?'SD card':'flash'}${o.free?', '+(o.free>2000?(o.free/1024).toFixed(1)+' GB':o.free+' MB')+' free':''}. You can download while it runs.</p>`;}
async function octDo(q){const r=await fetch('/api/octdrift?do='+q,{method:'POST'});if(!r.ok)return toast(await r.text());OD=await r.json();drawDrift();}
const octStart=()=>octDo(`start&keys=${$('octK').value}&interval=${+$('octI').value||5}&hours=${+$('octH').value||0}&settle=${+$('octS').value||500}`);
function octStop(){if(OD.state!=2||confirm('Stop the drift test? What is measured stays.'))octDo('stop');}
function octDel(){const s=$('octSes').value;if(s[0]=='a')return toast('Choose one test');if(confirm('Delete this drift test from the module? Download it first if you want to keep it.'))octDo('delete&session='+s);}
async function openOct(n){const k=$('octK')?$('octK').value=='1':OD.keys;if(await post('/api/calibrate?octdrift='+(n||(k?2:1))))toast('Look at the module: it is open on its screen');}
function calCard(){return `<div class="card"><h3>VCO calibration</h3><p>Measures how well an oscillator follows 1 V/oct and tells you which trimmer to turn.</p><p class="hint"><b>Patch it:</b> V/oct out to the oscillator, its audio to the input that belongs to it. Let it warm up for half an hour first. The CV outs go to 0 V while it runs.</p>
  <div class="btns"><button class="pri" onclick="openCal()">Open on the module</button></div></div>`;}
async function openCal(){if(await post('/api/calibrate'))toast('Look at the module: calibration is open on its screen');}
function sweepCard(){return `<div class="card"><h3>Piano sweep</h3><p>Plays all the piano keys the oscillator can reach, measures how far each one is off, and keeps the result in a logfile for that oscillator. Takes about 3 minutes.</p><p class="hint"><b>Patch it:</b> as for the calibration, and do that one first. Start it on the module: it first shows the note at 0 V, so you can tune it. With SW3 at &minus;5..+5 V and 0 V tuned to C4 it plays all 88 keys. Then choose <b>Use as correction</b> on the module, and sweep once more to check it. Keys at the very end of the voltage range are measured and marked, but not used: there the module runs out of volts, not the oscillator.</p>
  <div class="btns"><button class="pri" onclick="openSweep()">Open on the module</button><button onclick="getSweep(1)">Logfile VCO 1</button><button onclick="getSweep(2)">Logfile VCO 2</button><button onclick="getSweep(1,1)">Check VCO 1</button><button onclick="getSweep(2,1)">Check VCO 2</button></div></div>`;}
let MO=null,monT=0;
function monCard(){return `<div class="card" style="grid-column:1/-1"><h3>Oscillator monitor</h3><p>Listens to both oscillators while you play or leave them on. When a pitch has been stable for 5 seconds it shows how far it is from the closest note, and how much it drifts from then on. It never changes the pitch.</p>
  <div class="row"><span class="seg" id="monOn"></span> Warn above <input id="monLim" type="number" min="0" max="50" style="width:64px" onchange="setMon('limit='+(+this.value||0))"> ct <span class="hint">0 = never. The warning also comes up on the module's screen.</span></div>
  <div id="monOut"></div><div class="btns"><button onclick="setMon('restart=1')">Start again from 0</button><button onclick="openMon()">Open on the module</button><a href="/"><button>Drift log</button></a></div></div>`;}
const ctS=v=>(v>0?'+':'')+v.toFixed(1),durS=s=>s<60?s+' s':s<3600?Math.floor(s/60)+' min':s<172800?(s/3600).toFixed(1)+' hours':(s/86400).toFixed(1)+' days';
function drawMon(){if(!MO||!$('monOn'))return;$('monOn').innerHTML=['Off','On'].map((t,k)=>`<span class="${k==+MO.on?'on':''}" onclick="setMon('on=${k}')">${t}</span>`).join('');
 if(document.activeElement!=$('monLim'))$('monLim').value=MO.limit;
 $('monOut').innerHTML=MO.on?`<table><tr class="hint"><td></td><td>note</td><td>off</td><td>drift</td><td>lowest / highest</td><td>stable for</td></tr>${MO.osc.map((m,i)=>`<tr${m.state==3?'':' class="hint"'}><td>Oscillator ${i+1}</td>`+(m.started?`<td><b>${note(m.note)}</b></td><td class="${m.warn?'bad':''}">${ctS(m.dev)} ct</td><td>${ctS(m.drift)} ct</td><td>${ctS(m.low)} / ${ctS(m.high)}</td><td>${m.state==3?durS(m.seconds):m.state==2?'waits for 5 s on one note':'no signal'}</td></tr>`:`<td colspan="5">${m.state==1?'no signal':'waits for 5 s on one note'}</td></tr>`)).join('')}</table>`:'';}
async function setMon(q){const r=await fetch('/api/monitor?'+q,{method:'POST'});if(!r.ok)return toast(await r.text());MO=await r.json();drawMon();}
// Only while this tab is open, and slowly: every request costs WiFi traffic
async function monPoll(){clearTimeout(monT);if(location.hash!='#tools')return;if(!document.hidden){try{MO=await (await fetch('/api/monitor')).json();drawMon();OD=await (await fetch('/api/octdrift')).json();drawDrift();}catch(e){}}monT=setTimeout(monPoll,OD&&OD.th&&OD.th.q&&[1,3].includes(OD.th.q.phase)?1500:5000);}
let monWas=[0,0];
function monWarn(l){if(!l)return;l.forEach(([w,n,d],i)=>{if(w&&!monWas[i])toast(`Oscillator ${i+1} is out of tune: ${note(n)} ${ctS(d)} ct`);monWas[i]=w;});}
async function openMon(){if(await post('/api/calibrate?monitor=1'))toast('Look at the module: the oscillator monitor is open on its screen');}
async function openSweep(){if(await post('/api/calibrate?sweep=1'))toast('Look at the module: the piano sweep is open on its screen');}
async function getSweep(n,c){const r=await fetch('/api/vco?osc='+n+(c?'&check=1':''));if(!r.ok)return toast(await r.text());
 const a=document.createElement('a');a.href=URL.createObjectURL(await r.blob());a.download='vco'+n+(c?'-check':'-sweep')+'.csv';a.click();setTimeout(()=>URL.revokeObjectURL(a.href),5000);}
function presetDetail(i){const p=PR[i];patchDetail(p.name,p.text,p.about,p.wiring);}
// ---- the patch list: [{p: true = preset, name}], stored on the module as lines "P:name" / "S:name"
let SL=[];
const slText=l=>l.map(x=>(x.p?'P:':'S:')+x.name).join('\n'),slRead=t=>t.split('\n').filter(x=>/^[PS]:./.test(x)).map(x=>({p:x[0]=='P',name:x.slice(2)}));
async function saveList(l){const r=await fetch('/api/setlist',{method:'POST',headers:{'Content-Type':'text/plain'},body:slText(l)});if(!r.ok)return toast(await r.text());SL=slRead(await r.text());drawList();drawCards();}
async function loadList(){const r=await fetch('/api/setlist');if(r.ok){SL=slRead(await r.text());drawList();drawCards();}}
function drawList(){$('setl').innerHTML=SL.map((x,i)=>`<li class="${x.name==P.name?'act':''}"><i>${i+1}</i> <span></span> <button onclick="moveList(${i},-1)" title="earlier">&#8592;</button><button onclick="moveList(${i},1)" title="later">&#8594;</button><button onclick="saveList(SL.filter((_,k)=>k!=${i}))" title="take out">&times;</button></li>`).join('')||'<li class="hint">empty: use "Add to list" on the patches below</li>';
 SL.forEach((x,i)=>$('setl').children[i].querySelector('span').textContent=x.name);
 let nb=0;for(let b=1;b<=8;b++)if(+V['btn'+b+'.func']==7){nb=b;break;}$('nextBtn').innerHTML='<option value="0">none</option>'+N8.map(b=>`<option value="${b+1}"${b+1==nb?' selected':''}>button ${b+1}</option>`).join('');}
function moveList(i,d){const l=[...SL],j=i+d;if(j<0||j>=l.length)return;[l[i],l[j]]=[l[j],l[i]];saveList(l);}
const inList=(p,n)=>SL.findIndex(x=>x.p==p&&x.name==n);
function toggleList(p,n){const i=inList(p,n);saveList(i<0?[...SL,{p,name:n}]:SL.filter((_,k)=>k!=i));}
const listBtn=(p,n)=>`<button onclick="toggleList(${p},'${n}')">${inList(p,n)<0?'Add to list':'In list: '+(inList(p,n)+1)}</button>`;
async function setNextBtn(b){const o={};for(let k=1;k<=8;k++)if(+V['btn'+k+'.func']==7)o['btn'+k+'.func']=10;if(b)o['btn'+b+'.func']=7;if(Object.keys(o).length)await setMany(o);drawList();}
async function stepPatch(d){if(await post('/api/setlist/step?d='+d)){await new Promise(r=>setTimeout(r,500));await reload();}}
async function list(){const l=await (await fetch('/api/patches')).json();
 PT=await Promise.all(l.list.map(p=>fetch('/api/patches/file?name='+encodeURIComponent(p.name)).then(r=>r.text()).catch(()=>'')));PL=l;drawCards();return l;}
async function presets(){PR=await (await fetch('/api/presets')).json();STY=await (await fetch('/api/styles')).json();catBar();drawCards();}
// Another type or patching style for a saved patch: change that line in its file and upload it again
async function remeta(n,key,v){const k=PL.list.findIndex(p=>p.name==n);if(k<0)return;let t=PT[k].replace(new RegExp('^meta\\.'+key+'=.*\\n?','m'),'');
 if(v)t=t.replace(/^(#[^\n]*\n)?/,m=>m+'meta.'+key+'='+v+'\n');
 await fetch('/api/patches/upload?name='+encodeURIComponent(n),{method:'POST',headers:{'Content-Type':'text/plain'},body:t});list();}
async function preset(i){smpLater();await post('/api/presets/load?i='+i);await reload();}
async function load(n){smpLater();await post('/api/patches/load?name='+encodeURIComponent(n));await reload();}
async function save(n,cat,sty){if(!n.trim())return toast('Give the patch a name');localStorage.setItem('npos:'+n,JSON.stringify({...AP,...NPOS}));await post('/api/patches/save?name='+encodeURIComponent(n)+(cat?'&cat='+encodeURIComponent(cat):'')+(sty?'&style='+encodeURIComponent(sty):''));toast('saved as '+n);await reload();}
async function del(n){if(confirm('Delete patch '+n+'?')){await post('/api/patches/delete?name='+encodeURIComponent(n));await reload();}}
async function newPatch(){if(confirm('Start a new, empty patch? Under Patch cables you can start with a template. Save the current one first if you want to keep it.')){await post('/api/patches/new');await reload();}}
async function dlAll(){const l=await (await fetch('/api/patches')).json();for(const p of l.list){const a=document.createElement('a');a.href='/api/patches/file?name='+encodeURIComponent(p.name);a.download=p.name+'.txt';a.click();await new Promise(r=>setTimeout(r,400));}}
$('up').onchange=async e=>{for(const f of e.target.files){const n=f.name.replace(/\.txt$/,'');const r=await fetch('/api/patches/upload?name='+encodeURIComponent(n),{method:'POST',headers:{'Content-Type':'text/plain'},body:await f.text()});if(!r.ok)toast(f.name+': '+await r.text());}e.target.value='';list();};
// ---------------------------------------------------------------- song: MIDI file import (all in the browser, the module only gets the steps)
// A Standard MIDI File = a header (ticks per quarter note) + tracks of events with delta times.
function parseMidi(buf){const d=new DataView(buf);let p=0;
 const str=n=>{let s='';for(let i=0;i<n;i++)s+=String.fromCharCode(d.getUint8(p+i));p+=n;return s};
 if(str(4)!=='MThd')throw 'not a MIDI file';const hl=d.getUint32(p);p+=4;const nt=d.getUint16(p+2),ppq=d.getUint16(p+4);p+=hl;
 if(ppq&0x8000)throw 'SMPTE timing is not supported';
 const tracks=[];
 for(let t=0;t<nt&&p+8<=d.byteLength;t++){const id=str(4),len=d.getUint32(p);p+=4;const end=Math.min(p+len,d.byteLength);
  if(id!=='MTrk'){p=end;continue}
  let tick=0,rs=0,name='',notes=[],open={};
  const vlq=()=>{let v=0,b;do{b=d.getUint8(p++);v=v*128+(b&127)}while(b&128&&p<end);return v};
  while(p<end){tick+=vlq();let st=d.getUint8(p);
   if(st<0x80)st=rs;else{p++;if(st<0xF0)rs=st;}
   if(st===0xFF){const ty=d.getUint8(p++),l=vlq();if(ty===3)for(let i=0;i<l;i++)name+=String.fromCharCode(d.getUint8(p+i));p+=l;continue}
   if(st===0xF0||st===0xF7){p+=vlq();continue}
   const ty=st&0xF0,ch=st&15,a=d.getUint8(p++),b=(ty===0xC0||ty===0xD0)?0:d.getUint8(p++);
   if(ty===0x90&&b>0){(open[ch*128+a]=open[ch*128+a]||[]).push(notes.length);notes.push({n:a,v:b,ch,s:tick,e:-1})}
   else if(ty===0x80||(ty===0x90&&b===0)){const q=open[ch*128+a];if(q&&q.length)notes[q.shift()].e=tick}}
  notes.forEach(x=>{if(x.e<0)x.e=tick});tracks.push({name:name||('Track '+(t+1)),notes,end:tick});p=end;}
 return {ppq,tracks};}
const SPB={16:8,14:4,15:6,11:2,13:3};  // steps per quarter note for each grid
let MID=null;
// Notes -> 1 or 2 voices of steps: 0 rest, n new note, 128+n held (tie)
function convert(){
 const t=+$('iTrack').value,ch=$('iCh').value,poly=$('iPoly').value,grid=+$('iGrid').value,spb=SPB[grid];
 const tps=MID.ppq/spb,start=(Math.max(1,+$('iStart').value)-1)*4*MID.ppq,tr=+$('iTr').value;
 let src=t<0?MID.tracks.flatMap(x=>x.notes):MID.tracks[t].notes;if(ch!=='all')src=src.filter(x=>x.ch==+ch);
 const maxSteps=Math.min(2048,Math.max(1,+$('iBars').value)*4*spb);
 const ev=[];let last=0;
 src.forEach((x,id)=>{const s=Math.round((x.s-start)/tps),e=Math.max(s+1,Math.round((x.e-start)/tps));
  if(e<=0||s>=maxSteps)return;const n=Math.min(127,Math.max(1,x.n+tr));ev.push({id,n,s:Math.max(0,s),e:Math.min(e,maxSteps),t:x.s});last=Math.max(last,Math.min(e,maxSteps));});
 const bar=4*spb,steps=Math.max(bar,Math.min(maxSteps,Math.ceil(last/bar)*bar));
 const two=poly.startsWith('split'),A=new Array(steps).fill(0),B=new Array(steps).fill(0),prev=[-1,-1];
 let poly2=0;
 for(let i=0;i<steps;i++){let act=ev.filter(x=>x.s<=i&&i<x.e);if(act.length>1)poly2++;
  if(poly==='high'||poly==='split')act.sort((a,b)=>b.n-a.n);else if(poly==='low'||poly==='splitlow')act.sort((a,b)=>a.n-b.n);else act.sort((a,b)=>b.t-a.t);
  [A,B].forEach((Vv,k)=>{const x=act[k];if(!x||(k&&!two)){Vv[i]=0;prev[k]=-1;return}
   Vv[i]=x.id===prev[k]?128+x.n:x.n;prev[k]=x.id;});}
 const txt='# SynthPatch song (from '+$('midFile').files[0].name+')\nsteps='+steps+'\ndiv='+grid+'\na='+A.join(',')+'\n'+(two?'b='+B.join(',')+'\n':'');
 $('impInfo').textContent=`${ev.length} notes, ${steps} steps (${steps/bar} bars), chords on ${poly2} steps`+(two?'':poly2?' (only one note of each chord kept)':'');
 drawRoll(steps,[A].concat(two?[B]:[]));return txt;}
function drawRoll(steps,voices){const c=$('roll'),g=c.getContext('2d');g.fillStyle=cssv('--panel2');g.fillRect(0,0,c.width,c.height);
 const all=voices.flat().filter(x=>x).map(x=>x&127);if(!all.length)return;const lo=Math.min(...all)-1,hi=Math.max(...all)+1,w=c.width/steps,h=c.height/(hi-lo+1);
 const col=[cssv('--note'),cssv('--pitch')];voices.forEach((Vv,k)=>{g.fillStyle=col[k];Vv.forEach((x,i)=>{if(!x)return;g.fillRect(i*w,(hi-(x&127))*h,Math.max(1,Vv[i+1]>128?w+0.5:w-1),Math.max(2,h-1));});});
 g.strokeStyle=cssv('--grid');for(let i=0;i<steps;i+=16){g.beginPath();g.moveTo(i*w,0);g.lineTo(i*w,c.height);g.stroke();}}
function songFromText(t){const o={};t.split('\n').forEach(l=>{const i=l.indexOf('=');if(i>0&&l[0]!='#')o[l.slice(0,i)]=l.slice(i+1)});
 return {steps:+o.steps||0,voices:[o.a,o.b].filter(Boolean).map(s=>s.split(',').map(Number))};}
async function showSong(){const t=await (await fetch('/api/song')).text(),s=songFromText(t);if(s.steps)drawRoll(s.steps,s.voices);else drawRoll(1,[[0]]);}
$('midFile').onchange=async e=>{const f=e.target.files[0];if(!f)return;try{MID=parseMidi(await f.arrayBuffer());}catch(err){toast(err);return}
 $('iTrack').innerHTML='<option value="-1">all tracks</option>'+MID.tracks.map((t,i)=>`<option value="${i}">${t.name} (${t.notes.length} notes)</option>`).join('');
 const best=MID.tracks.reduce((b,t,i)=>t.notes.length>(b<0?0:MID.tracks[b].notes.length)?i:b,-1);$('iTrack').value=best;
 $('iCh').innerHTML='<option value="all">all</option>'+Array.from({length:16},(_,i)=>`<option value="${i}">${i+1}</option>`).join('');
 $('iName').value=f.name.replace(/\.midi?$/i,'').replace(/[^A-Za-z0-9 _-]/g,'').slice(0,24);$('imp').style.display='';convert();};
['iTrack','iCh','iPoly','iGrid','iStart','iBars','iTr'].forEach(id=>$(id).addEventListener('change',()=>MID&&convert()));
async function sendSong(){const n=$('iName').value.trim();if(!n)return toast('Give the song a name');const txt=convert();
 const r=await fetch('/api/songs/upload?load=1&name='+encodeURIComponent(n),{method:'POST',headers:{'Content-Type':'text/plain'},body:txt});
 if(!r.ok)return toast(await r.text());await setv('seq.source',1);songs();}
async function songs(){const l=await (await fetch('/api/songs')).json();
 $('songInfo').textContent=(l.loaded?`Loaded: ${l.loaded}, ${l.steps} steps, ${l.voices} voice${l.voices>1?'s':''}.`:'No song loaded.')+` Songs are stored on the ${l.sd?'SD card':'flash (no SD card found)'}.`;
 $('slist').innerHTML=l.list.length?l.list.map(s=>`<tr><td>${s.name===l.loaded?'<b>'+s.name+'</b>':s.name}</td><td class="hint">${(s.bytes/1024).toFixed(1)} KB</td>
  <td><button onclick="songLoad('${s.name}')">Load</button></td><td><a href="/api/songs/file?name=${encodeURIComponent(s.name)}"><button>Download</button></a></td>
  <td><button class="bad" onclick="songDel('${s.name}')">Delete</button></td></tr>`).join(''):'<tr><td class="hint">No songs yet: import a .mid file above.</td></tr>';showSong();}
async function songLoad(n){await post('/api/songs/load?name='+encodeURIComponent(n));await setv('seq.source',1);songs();}
async function songDel(n){if(confirm('Delete song '+n+'?')){await post('/api/songs/delete?name='+encodeURIComponent(n));songs();}}
function bind(id,key){const e=$(id);e.value=V[key];e.onchange=()=>setv(key,e.value);}
// ---------------------------------------------------------------- v3.57 clips from and to Ableton Live (all in the browser)
// Three kinds of files: .mid (Export MIDI Clip), .alc (a clip from Live's own library) and .als (a whole Live Set). The
// last two are XML, packed with gzip. Whatever it was, it becomes a list of clips: {name, len, notes:[{n,v,s,e}]},
// with the times in beats from the start of the clip. A bank is one note at a time and at most 64 steps.
let CLIPS=[],CGRID=14;
const kid=(e,t)=>e?[...e.children].find(c=>c.tagName==t):null,kval=(e,t)=>{const k=kid(e,t);return k?k.getAttribute('Value')||'':'';};
function midClips(buf,file){const m=parseMidi(buf),ts=m.tracks.filter(t=>t.notes.length);
 return ts.map(t=>{const end=Math.max(t.end,...t.notes.map(x=>x.e))/m.ppq;return {name:ts.length>1?t.name:file.replace(/\.\w+$/,''),len:Math.max(1,Math.ceil(end-0.01)),notes:t.notes.map(x=>({n:x.n,v:x.v,s:x.s/m.ppq,e:x.e/m.ppq}))};});}
async function liveClips(buf,file){const b=new Uint8Array(buf);let t;
 if(b[0]==0x1f&&b[1]==0x8b){if(!window.DecompressionStream)throw 'this browser is too old to open Live files, use a .mid file';t=await new Response(new Blob([buf]).stream().pipeThrough(new DecompressionStream('gzip'))).text();}else t=new TextDecoder().decode(b);
 const x=new DOMParser().parseFromString(t,'text/xml');if(!x.querySelector('Ableton'))throw 'not a file of Ableton Live';
 return [...x.getElementsByTagName('MidiClip')].map(c=>{const lp=kid(c,'Loop'),a=+kval(lp,'LoopStart')||0,z=+kval(lp,'LoopEnd')||0,tr=c.closest('MidiTrack'),nm=kval(c,'Name'),notes=[];
  for(const k of c.getElementsByTagName('KeyTrack')){const n=+kval(k,'MidiKey');for(const q of k.getElementsByTagName('MidiNoteEvent')){const s=+q.getAttribute('Time')-a,d=+q.getAttribute('Duration');
   if(q.getAttribute('IsEnabled')!='false'&&s>=-0.001&&s<z-a)notes.push({n,v:Math.round(+q.getAttribute('Velocity')||100),s:Math.max(0,s),e:Math.min(s+d,z-a)});}}
  const track=tr?kval(kid(tr,'Name'),'EffectiveName'):'';return {name:nm||track||file.replace(/\.\w+$/,''),track:nm?track:'',len:z-a,notes};}).filter(c=>c.notes.length&&c.len>0);}
// The step length that suits most clips: 1/16, triplets if the notes are clearly there, 1/8 if that makes a long clip fit
function clipGrid(cs){const all=cs.flatMap(c=>c.notes),off=q=>all.reduce((a,x)=>a+Math.abs(x.s*q-Math.round(x.s*q))/q,0)/(all.length||1);
 if(off(6)<off(4)*0.5&&off(4)>0.01)return 15;return cs.some(c=>c.len>16)&&all.every(x=>Math.abs(x.s*2-Math.round(x.s*2))<0.12)?11:14;}
// One clip -> the 64 notes and velocities of a bank
function clipSteps(c,grid,pick){const q=SPB[grid],full=Math.max(1,Math.ceil(c.len*q-0.01)),steps=Math.min(64,full),n=Array(64).fill(0),v=Array(64).fill(0);let chords=0,prev=null;
 const ev=c.notes.map(x=>{let s=Math.round(x.s*q),e=Math.max(s+1,Math.round(x.e*q));const w=s>=full;if(w){s=0;e=1;}return {x,s,e,w};});  // w = played just before the end: the first step of the next round, if that is free
 for(let i=0;i<steps;i++){let a=ev.filter(o=>o.s<=i&&i<o.e);if(a.some(o=>!o.w))a=a.filter(o=>!o.w);if(new Set(a.map(o=>o.x.n)).size>1)chords++;
  a.sort((p,r)=>pick=='low'?p.x.n-r.x.n||r.s-p.s:pick=='last'?r.x.s-p.x.s:r.x.n-p.x.n||r.s-p.s);const o=a[0];
  if(o){n[i]=Math.min(127,Math.max(1,o.x.n));v[i]=o===prev?15:Math.min(14,Math.max(1,Math.round(o.x.v/9)));}prev=o||null;}
 return {n,v,steps,full,chords};}
// Drums: the first 8 pads of a Drum Rack (C1 = note 36 and up) are the 8 rows
function clipDrums(c,grid){const q=SPB[grid],full=Math.max(1,Math.ceil(c.len*q-0.01)),steps=Math.min(64,full),l=N8.map(()=>Array(64).fill('-'));let lost=0;
 for(const x of c.notes){const s=Math.round(x.s*q)%full,k=x.n-36;if(k<0||k>7)lost++;else if(s<steps)l[k][s]='x';}
 return {l:l.map(a=>a.join('').replace(/-+$/,'')),steps,full,lost};}
async function openClips(files){const got=[];for(const f of files){try{const b=await f.arrayBuffer();got.push(...(/\.midi?$/i.test(f.name)?midClips(b,f.name):await liveClips(b,f.name)));}catch(e){toast(f.name+': '+(typeof e=='string'?e:'cannot read this file'));}}
 if(got.length){CLIPS=got;CGRID=clipGrid(got);
  const free=[1,2,3,4,5,6,7,8].filter(b=>!bFull(SQ,b)).map(b=>`${SQ}.${b}`),fd=[1,2,3,4,5,6,7,8].filter(p=>!pFull(p)).map(p=>'d.'+p),few=got.length<=8;
  got.forEach(c=>{c.to=few?((/drum|kit|perc|beat/i.test(c.name+' '+(c.track||''))?fd:free).shift()||''):'';});}
 else if(files.length)toast('No MIDI clips with notes in there');
 openSeq(5);}
const CLIPTO=()=>[[1,'Sequencer 1, bank '],[2,'Sequencer 2, bank '],['d','Drum pattern ']].map(([s,t])=>`<optgroup label="${t.replace(/(, bank)? $/,'')}">`+[1,2,3,4,5,6,7,8].map(b=>`<option value="${s}.${b}">${t}${b}${(s=='d'?pFull(b):bFull(s,b))?' (replace)':''}</option>`).join('')+'</optgroup>').join('');
function drawClips(){const g=+CGRID,bars=x=>+(x/SPB[g]/4).toFixed(2),pick=localStorage.cpick||'high';
 $('clips').innerHTML=`<div id="clipDrop"><b>Drop a clip or a whole Live Set here</b><br><span class="hint">.mid, .alc or .als. You can drop it anywhere on this page.</span><br><button onclick="$('clipFile').click()">Choose a file</button></div>
 ${CLIPS.length?`<div class="seqrow"><div><label>one step is</label><select id="clGrid" onchange="CGRID=+this.value;drawClips()">${[[14,'1/16'],[15,'1/16T'],[11,'1/8'],[13,'1/8T'],[16,'1/32']].map(([k,t])=>`<option value="${k}"${k==g?' selected':''}>${t}</option>`).join('')}</select></div>
  <div><label>of a chord it plays</label><select id="clPick" onchange="localStorage.cpick=this.value;drawClips()">${[['high','the highest note'],['low','the lowest note'],['last','the newest note']].map(([k,t])=>`<option value="${k}"${k==pick?' selected':''}>${t}</option>`).join('')}</select></div>
  <span style="flex:1"></span><button class="pri" id="clSend" onclick="sendClips()">Send to the module</button></div>
 <table class="cliptab">${CLIPS.map((c,i)=>{const d=c.to[0]=='d',r=d?clipDrums(c,g):clipSteps(c,g,pick),w=[];if(r.full>64)w.push(`only the first ${bars(64)} of ${bars(r.full)} bars fit`);if(r.lost)w.push(`${r.lost} note${r.lost>1?'s':''} outside C1-G1 (in Live) left out`);if(r.chords)w.push('has chords');
  return `<tr><td><b>${esc(c.name)}</b>${c.track?`<br><small class="hint">${esc(c.track)}</small>`:''}</td><td class="hint">${bars(r.full)} bar${bars(r.full)==1?'':'s'}, ${c.notes.length} notes${w.length?'<br>'+w.join(', '):''}</td>
  <td><select data-c="${i}" onchange="CLIPS[${i}].to=this.value;drawClips()"><option value="">do not send</option>${CLIPTO()}</select></td></tr>`;}).join('')}</table>`:''}
 <p class="hint">In Live: right-click a MIDI clip and choose Export MIDI Clip, or save your set and drop the .als file. To go back, choose Save as MIDI clip at a sequencer bank or a drum pattern, and drag that file into Live.</p>`;
 document.querySelectorAll('.cliptab select').forEach(s=>s.value=CLIPS[+s.dataset.c].to);}
async function sendClips(){const l=CLIPS.filter(c=>c.to);if(!l.length)return toast('Choose where a clip goes');if(new Set(l.map(c=>c.to)).size<l.length)return toast('Two clips go to the same place');
 const o={},pick=localStorage.cpick||'high';
 for(const c of l){const [s,b]=c.to.split('.');
  if(s=='d'){const r=clipDrums(c,CGRID);N8.forEach(k=>o[pKey(k,+b)]=r.l[k]);o[pSteps(+b)]=r.steps;o['drum.div']=CGRID;o['drum.on']=1;}
  else{const r=clipSteps(c,CGRID,pick),t=noteText(+s,+b,r);Object.assign(o,t);o[bKey(+s,+b,'steps')]=r.steps;o[bKey(+s,1,'div')]=CGRID;if(s=='1')o['seq.source']=0;else o['seq2.on']=1;}}
 $('clSend').disabled=true;const e=Object.entries(o);for(let i=0;i<e.length;i+=24)await setMany(Object.fromEntries(e.slice(i,i+24)));  // in pieces: a request may not get too long
 const [s,b]=l[0].to.split('.');if(s=='d'){openSeq(4);await patSel(+b);}else{openSeq(+s);SP=0;await bankSel(+b);}
 const n=+s;toast(l.length+(l.length>1?' clips are':' clip is')+' in the module. '+(s!='d'&&vSeq(0)!=n&&vSeq(1)!=n?'To hear it, choose a V/oct at "pitch goes to".':'Save the patch to keep '+(l.length>1?'them.':'it.')));}
// ---- a bank as a .mid file: 96 ticks per beat, one track, as long as the bank so that it loops in Live
const STEPT=d=>[384,192,96,72,64,48,36,32,24,18,16,12,9,8,6,4,3][d]*4;
function midiBytes(name,len,notes){const vl=n=>{const r=[n&127];while(n>>=7)r.unshift(n&127|128);return r;},u=(n,k)=>Array.from({length:k},(_,i)=>n>>>8*(k-1-i)&255),ev=[],nm=[...name].map(c=>c.charCodeAt(0)&127);
 for(const x of notes)ev.push([x.s,1,[0x90,x.n,x.v]],[Math.min(x.e,len),0,[0x80,x.n,0]]);ev.sort((a,b)=>a[0]-b[0]||a[1]-b[1]);  // at the same moment: first the notes that end
 const t=[0,0xFF,3,...vl(nm.length),...nm];let at=0;for(const [k,,b] of ev){t.push(...vl(k-at),...b);at=k;}t.push(...vl(len-at),0xFF,0x2F,0);
 return new Uint8Array([77,84,104,100,...u(6,4),...u(0,2),...u(1,2),...u(96,2),77,84,114,107,...u(t.length,4),...t]);}
function saveMid(name,len,notes){if(!notes.length)return toast('There are no notes here yet');const a=document.createElement('a');a.href=URL.createObjectURL(new Blob([midiBytes(name,len,notes)],{type:'audio/midi'}));a.download=name+'.mid';a.click();setTimeout(()=>URL.revokeObjectURL(a.href),5000);}
function bankNotes(){const a=sqAll(),k=+V[Q('steps')],t=STEPT(+V[Q('div')]),g=Math.max(50,+V[Q('gate')])/100,r=[];
 for(let i=0;i<k;i++){if(!a.n[i])continue;const l=r[r.length-1];if(a.v[i]==15&&i&&l&&l.n==a.n[i]&&l.i==i-1){l.i=i;l.e+=t;}else r.push({n:a.n[i],v:a.v[i]&&a.v[i]<15?a.v[i]*9:100,s:i*t,e:Math.round((i+g)*t),i});}return r;}
const saveBank=()=>saveMid(`Sequencer ${SQ} bank ${bankOf()}`,V[Q('steps')]*STEPT(+V[Q('div')]),bankNotes());
function saveDrums(){const t=STEPT(+V['drum.div']),k=+V[pSteps(EP)],r=[];for(let s=0;s<k;s++)N8.forEach(l=>{if(dHit(l,s))r.push({n:36+l,v:100,s:s*t,e:s*t+(t>>1)});});saveMid('Drum pattern '+EP,k*t,r);}
$('clipFile').onchange=async e=>{await openClips([...e.target.files]);e.target.value='';};
const hasFiles=e=>e.dataTransfer&&[...e.dataTransfer.types].includes('Files')&&!(e.target.matches&&e.target.matches('input[type=file]'));
addEventListener('dragover',e=>{if(hasFiles(e))e.preventDefault();});
addEventListener('drop',e=>{if(!hasFiles(e))return;e.preventDefault();const f=[...e.dataTransfer.files].filter(x=>/\.(midi?|alc|als)$/i.test(x.name));if(f.length)openClips(f);else toast('Drop a .mid, .alc or .als file');});
function drawSongCtl(){$('sSrc').innerHTML=opts(C['seq.source']);bind('sSrc','seq.source');bind('sGate2','seq.gate');
 $('vA2').innerHTML=$('vB2').innerHTML=opts(C['voct.a']);bind('vA2','voct.a');bind('vB2','voct.b');}
// ---------------------------------------------------------------- tabs
const TABS=['rack','cables','patches','tools'];
function tab(){let t=(location.hash||'#rack').slice(1);if(t=='seq'||t=='song'){location.hash='#rack';openSeq(t=='seq'?1:3);return;}if(!TABS.includes(t))t='rack';TABS.forEach(s=>{$(s).style.display=s==t?'':'none';$('t'+s).classList.toggle('on',s==t);});closePopQuiet();render();}
function closePopQuiet(){$('pop').style.display='none';}
function render(){const t=(location.hash||'#rack').slice(1);if(t=='rack'||t=='')drawRack();else $('ed').innerHTML='';  // its ids are reused by the pop-up in the cables tab
 if(t=='cables')drawPatch();if(t=='patches')drawList();if(t=='tools'){if(!$('monOn'))drawTools();monPoll();}drawSeqWin();}
async function reload(){EP=0;EB=[0,0];if(S.seq)delete S.seq.bank,delete S.seq.bank2;delete S.drum_pat;await new Promise(r=>setTimeout(r,150));P=await (await fetch('/api/patch')).json();V=P.values;posLoad();undoReset();head();render();drawSongCtl();list();songs();drawList();}
window.onhashchange=tab;addEventListener('resize',()=>render());
document.addEventListener('pointerdown',e=>{const p=$('pop');if(p.style.display=='block'&&!p.contains(e.target)&&!e.target.closest('.cable,.mblk,.cab,.ctl'))closePop();});
(async()=>{setTheme(document.documentElement.dataset.theme);setLive(LIVE);C=await (await fetch('/api/patch/choices')).json();catBar();initPatch();initRoll();initDrums();P=await (await fetch('/api/patch')).json();V=P.values;posLoad();undoReset();loadTpl();head();tab();drawSongCtl();list();songs();presets();loadList();poll();})();
</script></body></html>)HTML";

}  // namespace patchpage

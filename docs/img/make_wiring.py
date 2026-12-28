"""Draws docs/img/wiring.svg: which part is on which pin of the ESP32-S3.
Run it again after a change:  python docs/img/make_wiring.py"""
import html
import pathlib

W, H = 1500, 1130
INK, DIM, LINE = "#17150f", "#6d685e", "#8a8376"
BLUE, RED, GREEN, OCHRE = "#2a62b0", "#b03a2e", "#39744a", "#8a6414"
out = []


def text(x, y, s, size=15, color=INK, anchor="start", bold=False):
    out.append(f'<text x="{x}" y="{y}" font-size="{size}" fill="{color}" text-anchor="{anchor}"'
               f'{" font-weight=\"600\"" if bold else ""}>{html.escape(s)}</text>')


def box(x, y, w, h, title, lines=(), color=INK):
    out.append(f'<rect x="{x}" y="{y}" width="{w}" height="{h}" rx="4" fill="#fff" stroke="{color}" stroke-width="1.6"/>')
    text(x + 12, y + 23, title, 16, INK, bold=True)
    for i, s in enumerate(lines):
        text(x + 12, y + 44 + 19 * i, s, 14, DIM)


def wire(x1, x2, y, label, color, arrow="end"):
    out.append(f'<line x1="{x1}" x2="{x2}" y1="{y}" y2="{y}" stroke="{color}" stroke-width="1.8" marker-{arrow}="url(#a{color[1:]})"/>')
    text((x1 + x2) / 2, y - 5, label, 13, color, "middle")


# ---- the ESP32 in the middle ----
EX, EW = 640, 220
out.append(f'<rect x="{EX}" y="90" width="{EW}" height="800" rx="4" fill="#ece7dc" stroke="{INK}" stroke-width="2"/>')
text(EX + EW / 2, 835, "ESP32-S3", 24, INK, "middle", True)
text(EX + EW / 2, 857, "WROOM-1-N16R2", 15, DIM, "middle")
text(EX + EW / 2, 877, "16 MB flash, 2 MB PSRAM", 14, DIM, "middle")

# ---- left: what comes in.  (title, lines, color, jack, [(signal, GPIO, direction)]) ----
LEFT = [
    ("SHT45", ["temperature, humidity", "on J21, 3.3 V"], BLUE, None, [("SDA", 38, "end"), ("SCL", 14, "start")]),
    ("PCM1808", ["audio converter, I2S", "24 bit, 48 kHz"], GREEN, ("IN L  J26", "IN R  J28"),
     [("DOUT", 42, "end"), ("MCLK", 35, "start"), ("BCK", 36, "start"), ("LRCK", 37, "start")]),
    ("3x 74HC165", ["shift registers: 24 inputs", "on 3 pins"], OCHRE, ("GATE 1-8  J2-J9", "10 buttons"),
     [("Q7", 48, "end"), ("PL", 3, "start"), ("CP", 47, "start")]),
    ("HCPL-0700", ["optocoupler, 31250 baud"], RED, ("MIDI IN  J20",), [("RX", 13, "end")]),
    ("Encoder", ["turn and push"], INK, None, [("A", 39, "end"), ("B", 40, "end"), ("SW", 41, "end")]),
]
# ---- right: what goes out ----
RIGHT = [
    ("2x DAC124S085 + TL074", ["8 outputs, 12 bit", "CV 1 2 5 6: 0..10 V", "CV 3 4 7 8: -5..+5 V"], GREEN, ("CV 1-8", "J10-J17"),
     [("SCLK", 18, "end"), ("DIN", 17, "end"), ("SYNC", 15, "end"), ("SYNC", 21, "end")]),
    ("DAC8562 + TL074", ["2 outputs, 16 bit, behind a", "74HCT125 (3.3 V to 5 V)", "SW3: 0..10 or -5..+5 V"], BLUE, ("V/OCT A  J22", "V/OCT B  J23"),
     [("SCLK", 18, "end"), ("DIN", 17, "end"), ("SYNC", 8, "end")]),
    ("TLC5916", ["LED driver"], OCHRE, ("8 button LEDs", "DS4-DS11"),
     [("SCLK, DIN", "18, 17", "end"), ("LE", 16, "end"), ("OE", 2, "end")]),
    ("DFR0664", ["screen ST7789, 320x240", "and micro-SD card", "on J18"], RED, None,
     [("SCLK", 12, "end"), ("MOSI", 11, "end"), ("MISO", 9, "start"), ("TFT CS", 10, "end"), ("DC", 6, "end"),
      ("RST", 5, "end"), ("BLK", 4, "end"), ("SD CS", 7, "end")]),
    ("DS3", ["status LED"], INK, None, [("LED", 1, "end")]),
]
ROW, GAP, BW = 27, 26, 215


def side(blocks, left):
    y = 90
    for title, lines, color, jacks, pins in blocks:
        h = max(len(pins) * ROW + 12, 38 + 19 * len(lines) + 6)
        x = 280 if left else 1000
        box(x, y, BW, h, title, lines, color)
        for i, (name, pin, arrow) in enumerate(pins):
            py = y + (h - len(pins) * ROW) / 2 + ROW * (i + .72)
            if left:
                wire(x + BW, EX, py, name, color, arrow)
                text(EX + 9, py + 5, str(pin), 14, INK, bold=True)
            else:
                wire(EX + EW, x, py, name, color, arrow)
                text(EX + EW - 9, py + 5, str(pin), 14, INK, "end", True)
        if jacks:
            jx = 40 if left else 1290
            box(jx, y + h / 2 - 34, 170, 68, jacks[0], jacks[1:], color)
            wire(*((jx + 170, x) if left else (x + BW, jx)), y + h / 2, "", color)
        y += h + GAP


side(LEFT, True)
side(RIGHT, False)
text(40, 44, "SynthPatch V2: wiring", 26, INK, bold=True)
text(40, 68, "Numbers in the grey block are GPIO numbers. An arrow shows which way the signal goes. All parts share GND.", 15, DIM)

# ---- power and the rack ----
y = 930
box(40, y, 440, 165, "Power", [
    "Eurorack +12 V, -12 V and GND from the rack",
    "+12 V > buck > +3.3 V: ESP32, logic, sensor",
    "+12 V > buck > +5 V: screen, LEDs, DACs",
    "+12 V and -12 V: op-amps (TL074)",
    "In the rack: J24 on, J19 off",
    "On USB only: J19 on, J24 off. Never both."], RED)
box(520, y, 460, 165, "Patch cables for measuring drift", [
    "oscillator 1 audio out (square)  >  IN L  J26",
    "V/OCT A  J22  >  oscillator 1 V/oct in",
    "oscillator 2 audio out (square)  >  IN R  J28",
    "V/OCT B  J23  >  oscillator 2 V/oct in",
    "SW3 on -5..+5 V, the same as in the menu"], BLUE)
box(1020, y, 440, 165, "Two boards", [
    "Main board: ESP32, DACs, buttons, screen, power",
    "Analog board: op-amps, jacks, PCM1808",
    "Stacked with 2x20 headers H1 and H2, 1x14 H3",
    "Full schematics: hardware/*.SchDoc (Altium)"], GREEN)

marks = "".join(
    f'<marker id="a{c[1:]}" viewBox="0 0 10 10" refX="9" refY="5" markerWidth="7" markerHeight="7" orient="auto-start-reverse">'
    f'<path d="M0 0L10 5L0 10z" fill="{c}"/></marker>' for c in (INK, BLUE, RED, GREEN, OCHRE))
svg = (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {W} {H}" font-family="Segoe UI, Helvetica, Arial, sans-serif">'
       f'<defs>{marks}</defs><rect width="{W}" height="{H}" fill="#fbfaf6"/>{"".join(out)}</svg>')
pathlib.Path(__file__).with_name("wiring.svg").write_text(svg, encoding="utf-8")

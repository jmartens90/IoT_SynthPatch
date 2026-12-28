# Shared geometry for the V2 Eurorack front panel (front view, panel origin bottom-left, mm).
HP = 22
W = 111.4            # 22HP = 111.76 nominal, minus tolerance (same as before)
H = 128.5            # Eurorack 3U
BOARD_X0, BOARD_Y0 = 5.0, 10.0      # V2 PcbDoc board corner (absolute)
BOARD_W, BOARD_H = 109.0, 108.0
OFF_X = (W - BOARD_W) / 2 - BOARD_X0          # +1.2 - 5.0
OFF_Y = (H - BOARD_H) / 2 - BOARD_Y0          # +10.25 - 10.0
def P(x, y): return (round(x + OFF_X, 3), round(y + OFF_Y, 3))

D_JACK, D_LED, D_TACT, D_KS01, D_TOGGLE, D_ENC = 6.2, 3.2, 4.0, 12.6, 6.5, 7.5
holes = []  # (x, y, d, tag)
cols = [19.0, 30.6, 42.2, 53.8, 65.4, 77.0, 88.6, 100.2]
for x in cols:
    holes.append((*P(x, 54.0), D_JACK, 'gate'))
    holes.append((*P(x, 33.0), D_JACK, 'cv'))
    holes.append((*P(x, 43.5), D_LED, 'led_cv'))
    holes.append((*P(x, 66.5), D_TACT, 'mute_btn'))
    holes.append((*P(x, 72.5), D_LED, 'led_mute'))
for x in (19.0, 30.6, 53.8, 88.6, 100.2):          # J22, J23, J20 MIDI, J26, J28
    holes.append((*P(x, 18.5), D_JACK, 'bottom'))
holes.append((*P(42.2, 18.5), D_TOGGLE, 'sw3'))
holes.append((*P(79.47, 85.95), D_KS01, 'sw13'))
holes.append((*P(79.47, 101.85), D_KS01, 'sw12'))
holes.append((*P(97.12, 96.56), D_ENC, 'enc'))      # EC11 shaft = between pin rows, not the comp origin

# TFT (DFR0664 on J18): module holes x 15.11/71.11, y 78.51/110.21 -> centre (43.11, 94.36)
MOD_C = (43.11, 94.36)
WIN = (44.0, 34.0); WIN_OFF = -3.5                   # visible 43x33, 5 mm from the module's left edge
win_c = P(MOD_C[0] + WIN_OFF, MOD_C[1])
POCKET_X = (MOD_C[0] - 30.3, MOD_C[0] + 25.8); POCKET_H = 36.6   # glass 51x36 + play (print only)

# Eurorack rail slots: 3 mm from top/bottom, x = 7.5 and 7.5 + (HP-3)*5.08
rail_slots = [(x, y) for x in (7.5, 7.5 + (HP - 3) * 5.08) for y in (3.0, H - 3.0)]
SLOT_D, SLOT_LEN = 3.2, 6.0

cv_lab = ['10V', '10V', '±5V', '±5V', '10V', '10V', '±5V', '±5V']
labels = []  # (x, y, text, size)
for i, x in enumerate(cols):
    labels.append((*P(x, 60.6), f'GATE {i+1}', 1.7))
    labels.append((*P(x, 27.3), f'CV{i+1}', 1.6))
    labels.append((*P(x, 24.8), cv_lab[i].replace('10V','0-10V'), 1.4))
for x, t in ((19.0, 'V/OCT B'), (30.6, 'V/OCT A'), (42.2, 'RANGE'), (53.8, 'MIDI IN'), (88.6, 'IN L'), (100.2, 'IN R')):
    labels.append((*P(x, 12.4), t, 1.7))
labels.append((W / 2, H - 13.6, 'IoT SYNTHPATCH', 3.0))

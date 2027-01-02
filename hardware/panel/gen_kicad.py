import os, sys, pcbnew
sys.path.insert(0, '/opt/panel'); import spec as S
out = sys.argv[1]; os.makedirs(out, exist_ok=True)
mm = pcbnew.FromMM
def V(x, y): return pcbnew.VECTOR2I(mm(x), mm(S.H - y))     # KiCad y points down
b = pcbnew.BOARD()
def rect(x0, y0, x1, y1):
    for (a, c) in (((x0, y0), (x1, y0)), ((x1, y0), (x1, y1)), ((x1, y1), (x0, y1)), ((x0, y1), (x0, y0))):
        s = pcbnew.PCB_SHAPE(b); s.SetShape(pcbnew.SHAPE_T_SEGMENT); s.SetStart(V(*a)); s.SetEnd(V(*c))
        s.SetLayer(pcbnew.Edge_Cuts); s.SetWidth(mm(0.1)); b.Add(s)
rect(0, 0, S.W, S.H)
wx, wy = S.win_c; rect(wx - S.WIN[0] / 2, wy - S.WIN[1] / 2, wx + S.WIN[0] / 2, wy + S.WIN[1] / 2)
def npth(x, y, d, slot=0):
    fp = pcbnew.FOOTPRINT(b); fp.SetPosition(V(x, y)); b.Add(fp)
    p = pcbnew.PAD(fp); p.SetAttribute(pcbnew.PAD_ATTRIB_NPTH)
    if slot:
        p.SetShape(pcbnew.PAD_SHAPE_OVAL); p.SetSize(pcbnew.VECTOR2I(mm(slot), mm(d)))
        p.SetDrillShape(pcbnew.PAD_DRILL_SHAPE_OBLONG); p.SetDrillSize(pcbnew.VECTOR2I(mm(slot), mm(d)))
    else:
        p.SetShape(pcbnew.PAD_SHAPE_CIRCLE); p.SetSize(pcbnew.VECTOR2I(mm(d), mm(d))); p.SetDrillSize(pcbnew.VECTOR2I(mm(d), mm(d)))
    p.SetLayerSet(p.UnplatedHoleMask()); p.SetPosition(V(x, y)); fp.Add(p)
    fp.Reference().SetVisible(False); fp.Value().SetVisible(False)
def cut_circle(x, y, d):
    s = pcbnew.PCB_SHAPE(b); s.SetShape(pcbnew.SHAPE_T_CIRCLE); s.SetCenter(V(x, y)); s.SetEnd(V(x + d / 2, y))
    s.SetLayer(pcbnew.Edge_Cuts); s.SetWidth(mm(0.1)); b.Add(s)
for x, y, d, t in S.holes:
    if d > 6.3: cut_circle(x, y, d)   # JLC: holes over 6.3 mm go on the outline layer (milled)
    else: npth(x, y, d)
for x, y in S.rail_slots: npth(x, y, S.SLOT_D, S.SLOT_LEN)
for x, y, t, sz in S.labels:
    tx = pcbnew.PCB_TEXT(b); tx.SetText(t); tx.SetPosition(V(x, y)); tx.SetLayer(pcbnew.F_SilkS)
    tx.SetTextSize(pcbnew.VECTOR2I(mm(sz * (1.0 if sz >= 2.5 else 0.8)), mm(sz))); tx.SetTextThickness(mm(max(0.15, sz * (0.18 if sz >= 2.5 else 0.12))))
    b.Add(tx)
fn = os.path.join(out, 'synthpatch_v2_panel.kicad_pcb'); pcbnew.SaveBoard(fn, b); b.SetFileName(fn)
pc = pcbnew.PLOT_CONTROLLER(b); po = pc.GetPlotOptions()
po.SetOutputDirectory(out); po.SetUseGerberProtelExtensions(True); po.SetPlotFrameRef(False)
po.SetSubtractMaskFromSilk(True); po.SetUseAuxOrigin(False)
for lay, name in ((pcbnew.F_Cu, 'F_Cu'), (pcbnew.B_Cu, 'B_Cu'), (pcbnew.F_SilkS, 'F_Silk'), (pcbnew.F_Mask, 'F_Mask'),
                  (pcbnew.B_Mask, 'B_Mask'), (pcbnew.Edge_Cuts, 'Edge_Cuts')):
    pc.SetLayer(lay); pc.OpenPlotfile(name, pcbnew.PLOT_FORMAT_GERBER, name); pc.PlotLayer()
pc.ClosePlot()
dw = pcbnew.EXCELLON_WRITER(b); dw.SetOptions(False, False, pcbnew.VECTOR2I(0, 0), True)
dw.SetFormat(True); dw.CreateDrillandMapFilesSet(out, True, False)
print('ok')

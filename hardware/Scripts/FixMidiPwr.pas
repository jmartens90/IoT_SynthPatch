{ FixMidiPwr: J20 MIDI to TRS Type A (tip = sink) + widen +12 input path to 0.5 mm. Does NOT save. }
Var
  Board : IPCB_Board;
  Log : TStringList;
  OX, OY : Double;
  EdgeCnt : Integer;

Function NetName(O : IPCB_Primitive) : String;
Begin
  If O.Net = Nil Then Result := '' Else Result := O.Net.Name;
End;

Function C2S(c : Integer) : String;
Begin
  Result := FormatFloat('0.000', CoordToMMs(c));
End;

Function IsNear(c : Integer; v : Double) : Boolean;
Begin
  { v is a DRC report coordinate; script coord = report + offset }
  Result := Abs(CoordToMMs(c) - v) < 0.01;
End;

Function TM(T : IPCB_Track; x1, y1, x2, y2 : Double) : Boolean;
Begin
  Result := (IsNear(T.X1, x1 + OX) And IsNear(T.Y1, y1 + OY) And IsNear(T.X2, x2 + OX) And IsNear(T.Y2, y2 + OY)) Or
            (IsNear(T.X1, x2 + OX) And IsNear(T.Y1, y2 + OY) And IsNear(T.X2, x1 + OX) And IsNear(T.Y2, y1 + OY));
End;

Function SegDist(px, py, x1, y1, x2, y2 : Double) : Double;
Var dx, dy, t, L : Double;
Begin
  dx := x2 - x1; dy := y2 - y1;
  L := dx*dx + dy*dy;
  If L < 1e-9 Then t := 0 Else t := ((px - x1)*dx + (py - y1)*dy) / L;
  If t < 0 Then t := 0;
  If t > 1 Then t := 1;
  Result := Sqrt(Sqr(px - (x1 + t*dx)) + Sqr(py - (y1 + t*dy)));
End;

Function EndConnected(T : IPCB_Track; x, y : Integer) : Boolean;
Var SIt : IPCB_SpatialIterator; O : IPCB_Primitive; tol : Integer; R : TCoordRect; ok : Boolean;
Begin
  Result := False;
  tol := MMsToCoord(0.02);
  SIt := Board.SpatialIterator_Create;
  SIt.AddFilter_ObjectSet(MkSet(eTrackObject, eArcObject, ePadObject, eViaObject, eRegionObject, eFillObject));
  SIt.AddFilter_LayerSet(AllLayers);
  SIt.AddFilter_Area(x - tol, y - tol, x + tol, y + tol);
  O := SIt.FirstPCBObject;
  While (O <> Nil) And (Not Result) Do
  Begin
    If (O.I_ObjectAddress <> T.I_ObjectAddress) And (NetName(O) = NetName(T)) Then
    Begin
      ok := False;
      If O.ObjectId = eTrackObject Then
      Begin
        If O.Layer = T.Layer Then
          ok := SegDist(x, y, O.X1, O.Y1, O.X2, O.Y2) <= (O.Width / 2 + tol);
      End
      Else If O.ObjectId = eViaObject Then
        ok := Sqrt(Sqr(1.0*(O.X - x)) + Sqr(1.0*(O.Y - y))) <= (O.Size / 2 + tol)
      Else If O.ObjectId = ePadObject Then
      Begin
        If (O.Layer = eMultiLayer) Or (O.Layer = T.Layer) Then
        Begin
          R := O.BoundingRectangle;
          ok := (x >= R.Left - tol) And (x <= R.Right + tol) And (y >= R.Bottom - tol) And (y <= R.Top + tol);
        End;
      End
      Else
        ok := (O.Layer = T.Layer);
      If ok Then Result := True;
    End;
    O := SIt.NextPCBObject;
  End;
  Board.SpatialIterator_Destroy(SIt);
End;

Function IsRouteLayer(L : Integer) : Boolean;
Begin
  Result := (L = eTopLayer) Or (L = eBottomLayer) Or (L = eMidLayer1) Or (L = eMidLayer2);
End;

Procedure AddNeighbours(T : IPCB_Track; Cand : TInterfaceList);
Var SIt : IPCB_SpatialIterator; O : IPCB_Track; tol : Integer; k : Integer;
Begin
  tol := MMsToCoord(0.02);
  For k := 1 To 2 Do
  Begin
    SIt := Board.SpatialIterator_Create;
    SIt.AddFilter_ObjectSet(MkSet(eTrackObject));
    SIt.AddFilter_LayerSet(AllLayers);
    If k = 1 Then SIt.AddFilter_Area(T.X1 - tol, T.Y1 - tol, T.X1 + tol, T.Y1 + tol)
    Else SIt.AddFilter_Area(T.X2 - tol, T.Y2 - tol, T.X2 + tol, T.Y2 + tol);
    O := SIt.FirstPCBObject;
    While O <> Nil Do
    Begin
      If (O.I_ObjectAddress <> T.I_ObjectAddress) And (O.Layer = T.Layer) And (NetName(O) = NetName(T)) And (Not O.InPolygon) And (Not O.InComponent) Then
        Cand.Add(O);
      O := SIt.NextPCBObject;
    End;
    Board.SpatialIterator_Destroy(SIt);
  End;
End;

Procedure DelTrack(T : IPCB_Track; why : String);
Begin
  Log.Add('del track ' + why + ' ' + NetName(T) + ' ' + Layer2String(T.Layer) + ' ' + C2S(T.X1) + ',' + C2S(T.Y1) + ' ' + C2S(T.X2) + ',' + C2S(T.Y2));
  Board.RemovePCBObject(T);
End;
Function FindNet(s : String) : IPCB_Net;
Var It : IPCB_BoardIterator; N : IPCB_Net;
Begin
  Result := Nil;
  It := Board.BoardIterator_Create;
  It.AddFilter_ObjectSet(MkSet(eNetObject));
  It.AddFilter_LayerSet(AllLayers);
  It.AddFilter_Method(eProcessAll);
  N := It.FirstPCBObject;
  While N <> Nil Do
  Begin
    If N.Name = s Then Result := N;
    N := It.NextPCBObject;
  End;
  Board.BoardIterator_Destroy(It);
End;

Function WidthAt(x, y : Double; L : Integer) : Integer;
Var SIt : IPCB_SpatialIterator; T : IPCB_Track; c, tol : Integer;
Begin
  Result := MMsToCoord(0.254);
  tol := MMsToCoord(0.02);
  c := 0;
  SIt := Board.SpatialIterator_Create;
  SIt.AddFilter_ObjectSet(MkSet(eTrackObject));
  SIt.AddFilter_LayerSet(AllLayers);
  SIt.AddFilter_Area(MMsToCoord(x + OX) - tol, MMsToCoord(y + OY) - tol, MMsToCoord(x + OX) + tol, MMsToCoord(y + OY) + tol);
  T := SIt.FirstPCBObject;
  While T <> Nil Do
  Begin
    If (T.Layer = L) And (Not T.InPolygon) Then Begin Result := T.Width; c := c + 1; End;
    T := SIt.NextPCBObject;
  End;
  Board.SpatialIterator_Destroy(SIt);
End;

Procedure AddTrk(x1, y1, x2, y2 : Double; L : Integer; w : Integer; nn : String);
Var T : IPCB_Track; N : IPCB_Net;
Begin
  N := FindNet(nn);
  T := PCBServer.PCBObjectFactory(eTrackObject, eNoDimension, eCreate_Default);
  T.X1 := MMsToCoord(x1 + OX); T.Y1 := MMsToCoord(y1 + OY);
  T.X2 := MMsToCoord(x2 + OX); T.Y2 := MMsToCoord(y2 + OY);
  T.Layer := L;
  T.Width := w;
  If N <> Nil Then T.Net := N;
  Board.AddPCBObject(T);
  If N <> Nil Then N.AddPCBObject(T);
  PCBServer.SendMessageToRobots(Board.I_ObjectAddress, c_Broadcast, PCBM_BoardRegisteration, T.I_ObjectAddress);
  Log.Add('added ' + nn + ' ' + Layer2String(L) + ' w=' + C2S(w) + ' ' + FloatToStr(x1) + ',' + FloatToStr(y1) + ' -> ' + FloatToStr(x2) + ',' + FloatToStr(y2));
End;



Function NewW(T : IPCB_Track) : Double;
Begin
  Result := 0;
  If TM(T, -260.096, -438.507, -257.151, -438.507) Or TM(T, -257.151, -438.507, -257.048, -438.404) Or
     TM(T, -263.017, -443.613, -263.017, -434.975) Or TM(T, -262.882, -444.127, -262.882, -443.748) Or
     TM(T, -262.882, -444.127, -262.796, -444.213) Or TM(T, -263.017, -443.613, -262.882, -443.748) Or
     TM(T, -263.017, -434.975, -262.485, -435.507) Or TM(T, -262.485, -435.507, -260.096, -435.507) Or
     TM(T, -262.796, -444.213, -262.355, -444.654) Or TM(T, -262.355, -444.654, -251.926, -444.654) Or
     TM(T, -251.926, -444.654, -251.521, -444.248) Or TM(T, -251.521, -444.248, -250.604, -444.248) Or
     TM(T, -250.604, -444.248, -250.103, -443.748) Or TM(T, -250.103, -448.604, -250.103, -445.799) Then Result := 0.5;
  If TM(T, -263.017, -434.975, -262.816, -434.774) Or TM(T, -262.816, -434.774, -261.455, -434.774) Or
     TM(T, -261.455, -434.774, -261.294, -434.612) Then Result := 0.3;
End;

Function OldMidi(T : IPCB_Track) : Boolean;
Begin
  Result := TM(T, -285.718, -526.871, -282.623, -526.871) Or TM(T, -286.893, -528.046, -285.718, -526.871) Or
            TM(T, -286.893, -534.396, -286.893, -528.046) Or TM(T, -286.893, -534.396, -284.805, -536.484) Or
            TM(T, -284.805, -536.484, -281.329, -536.484) Or TM(T, -281.329, -536.484, -281.296, -536.516) Or
            TM(T, -285.305, -535.171, -282.623, -535.171) Or TM(T, -285.75, -534.726, -285.305, -535.171) Or
            TM(T, -285.75, -534.726, -285.75, -528.856) Or TM(T, -285.75, -528.856, -285.558, -528.664) Or
            TM(T, -285.558, -528.664, -279.283, -528.664) Or TM(T, -282.623, -535.171, -282.323, -535.191);
End;

Procedure DoTracks;
Var It : IPCB_BoardIterator; T : IPCB_Track; LW, LD : TInterfaceList; i : Integer; w : Double;
Begin
  LW := TInterfaceList.Create; LD := TInterfaceList.Create;
  It := Board.BoardIterator_Create;
  It.AddFilter_ObjectSet(MkSet(eTrackObject));
  It.AddFilter_LayerSet(AllLayers);
  It.AddFilter_Method(eProcessAll);
  T := It.FirstPCBObject;
  While T <> Nil Do
  Begin
    If (Not T.InComponent) And (Not T.InPolygon) And IsRouteLayer(T.Layer) Then
    Begin
      If ((NetName(T) = 'NetC85_1') Or (NetName(T) = 'NetD15_1') Or (NetName(T) = '+12')) And (NewW(T) > 0) Then LW.Add(T);
      If ((NetName(T) = 'NetJ20_4') Or (NetName(T) = 'NetD11_2')) And OldMidi(T) Then LD.Add(T);
    End;
    T := It.NextPCBObject;
  End;
  Board.BoardIterator_Destroy(It);
  Log.Add('widen matched ' + IntToStr(LW.Count) + ' (expect 17), midi old matched ' + IntToStr(LD.Count) + ' (expect 12)');
  For i := 0 To LW.Count - 1 Do
  Begin
    T := LW.Items[i]; w := NewW(T);
    T.BeginModify; T.Width := MMsToCoord(w); T.EndModify; T.GraphicallyInvalidate;
    Log.Add('width ' + NetName(T) + ' ' + Layer2String(T.Layer) + ' ' + C2S(T.X1) + ',' + C2S(T.Y1) + ' -> ' + FloatToStr(w));
  End;
  If LD.Count = 12 Then
  Begin
    For i := 0 To LD.Count - 1 Do DelTrack(LD.Items[i], 'midi');
    AddTrk(-282.623, -526.871, -281.076, -526.871, eBottomLayer, MMsToCoord(0.254), 'NetD11_2');
    AddTrk(-281.076, -526.871, -279.283, -528.664, eBottomLayer, MMsToCoord(0.254), 'NetD11_2');
    AddTrk(-282.623, -535.171, -281.296, -536.516, eBottomLayer, MMsToCoord(0.25), 'NetJ20_4');
  End;
  LW.Free; LD.Free;
End;

Procedure SwapPads;
Var It : IPCB_BoardIterator; C : IPCB_Component; GI : IPCB_GroupIterator; P, P4, P5 : IPCB_Pad; N4, N5 : IPCB_Net;
Begin
  C := Nil; P4 := Nil; P5 := Nil;
  It := Board.BoardIterator_Create;
  It.AddFilter_ObjectSet(MkSet(eComponentObject));
  It.AddFilter_LayerSet(AllLayers);
  It.AddFilter_Method(eProcessAll);
  P := It.FirstPCBObject;
  While P <> Nil Do
  Begin
    If P.Name.Text = 'J20' Then C := P;
    P := It.NextPCBObject;
  End;
  Board.BoardIterator_Destroy(It);
  If C = Nil Then Begin Log.Add('J20 not found'); Exit; End;
  GI := C.GroupIterator_Create;
  GI.AddFilter_ObjectSet(MkSet(ePadObject));
  P := GI.FirstPCBObject;
  While P <> Nil Do
  Begin
    If P.Name = '4' Then P4 := P;
    If P.Name = '5' Then P5 := P;
    P := GI.NextPCBObject;
  End;
  C.GroupIterator_Destroy(GI);
  If (P4 = Nil) Or (P5 = Nil) Then Begin Log.Add('pads not found'); Exit; End;
  N4 := FindNet('NetJ20_4'); N5 := FindNet('NetD11_2');
  Log.Add('before: pad4 at ' + C2S(P4.X) + ',' + C2S(P4.Y) + ' net ' + NetName(P4) + '; pad5 at ' + C2S(P5.X) + ',' + C2S(P5.Y) + ' net ' + NetName(P5));
  P4.BeginModify; P4.Name := '5'; P4.Net := N5; P4.EndModify;
  P5.BeginModify; P5.Name := '4'; P5.Net := N4; P5.EndModify;
  Log.Add('after: tip-position pad now 5 / NetD11_2 (sink), other pad 4 / NetJ20_4 (source via R90)');
End;

Procedure FixMidiPwr;
Begin
  Board := PCBServer.GetCurrentPCBBoard;
  If Board = Nil Then Exit;
  OX := CoordToMMs(Board.XOrigin); OY := CoordToMMs(Board.YOrigin);
  Log := TStringList.Create;
  Try
    PCBServer.PreProcess;
    SwapPads;
    PCBServer.PostProcess;
  Except
    PCBServer.PostProcess; Log.Add('ERROR pads');
  End;
  Try
    PCBServer.PreProcess;
    DoTracks;
    PCBServer.PostProcess;
  Except
    PCBServer.PostProcess; Log.Add('ERROR tracks');
  End;
  Board.ViewManager_FullUpdate;
  Log.Add('done');
  Log.SaveToFile(ExtractFilePath(Board.FileName) + 'Scripts\fixmidi_log.txt');
  Log.Free;
End;

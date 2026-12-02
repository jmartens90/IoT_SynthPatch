{ FixDrcV2d (third pass; earlier pass, antennae + hole-to-hole already done by V2b): cleans DRC leftovers on the V2 main board. Does NOT save.
  1. removes net-antenna stubs (from DRC list) and the dangling chains behind them
  2. moves vias closer than 0.5 mm to the board edge inward (attached track ends follow)
  3. nudges one via for hole-to-hole
  4. sets Hole Size rule max to 3 mm (EC11 lugs 2.8 mm)
  5. re-positions designators that hit pads / other silk / board edge
  Log: Scripts\fixdrc3_log.txt }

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

Procedure FixAntennae;
Var It : IPCB_BoardIterator; T : IPCB_Track; V : IPCB_Via; Start, Cand, Vias : TInterfaceList;
    i, n : Integer; hit : Boolean; Done : TStringList;
Begin
  Start := TInterfaceList.Create;
  Vias := TInterfaceList.Create;
  Cand := TInterfaceList.Create;
  Done := TStringList.Create;

  It := Board.BoardIterator_Create;
  It.AddFilter_ObjectSet(MkSet(eTrackObject));
  It.AddFilter_LayerSet(AllLayers);
  It.AddFilter_Method(eProcessAll);
  T := It.FirstPCBObject;
  While T <> Nil Do
  Begin
    If (Not T.InPolygon) And (Not T.InComponent) Then
      If TM(T, -226.441, -461.391, -226.08, -461.752) Or
         TM(T, -226.487, -461.345, -226.441, -461.391) Or
         TM(T, -263.137, -436.88, -257.556, -436.88) Or
         TM(T, -263.175, -436.842, -263.137, -436.88) Or
         TM(T, -295.148, -434.213, -294.894, -434.467) Or
         TM(T, -295.148, -439.801, -295.148, -434.213) Then Start.Add(T);
    T := It.NextPCBObject;
  End;
  Board.BoardIterator_Destroy(It);

  It := Board.BoardIterator_Create;
  It.AddFilter_ObjectSet(MkSet(eViaObject));
  It.AddFilter_LayerSet(AllLayers);
  It.AddFilter_Method(eProcessAll);
  V := It.FirstPCBObject;
  While V <> Nil Do
  Begin
    hit := (IsNear(V.X, -262.763 + OX) And IsNear(V.Y, -433.959 + OY)) Or
           (IsNear(V.X, -270.025 + OX) And IsNear(V.Y, -466.494 + OY)) Or
           (IsNear(V.X, -308.102 + OX) And IsNear(V.Y, -474.853 + OY)) Or
           (IsNear(V.X, -308.523 + OX) And IsNear(V.Y, -538.829 + OY)) Or
           (IsNear(V.X, -319.123 + OX) And IsNear(V.Y, -538.829 + OY)) Or
           (IsNear(V.X, -322.023 + OX) And IsNear(V.Y, -538.829 + OY)) Or
           (IsNear(V.X, -326.123 + OX) And IsNear(V.Y, -538.829 + OY)) Or
           (IsNear(V.X, -329.961 + OX) And IsNear(V.Y, -538.829 + OY)) Or
           (IsNear(V.X, -322.039 + OX) And IsNear(V.Y, -433.753 + OY)) Or
           (IsNear(V.X, -329.961 + OX) And IsNear(V.Y, -458.362 + OY));
    If hit Then Vias.Add(V);
    V := It.NextPCBObject;
  End;
  Board.BoardIterator_Destroy(It);
  Log.Add('antenna tracks matched: ' + IntToStr(Start.Count) + ' (expect 6), vias matched: ' + IntToStr(Vias.Count) + ' (expect 10)');

  For i := 0 To Vias.Count - 1 Do
  Begin
    V := Vias[i];
    Log.Add('del via ' + NetName(V) + ' ' + C2S(V.X) + ',' + C2S(V.Y));
    Board.RemovePCBObject(V);
  End;
  For i := 0 To Start.Count - 1 Do
  Begin
    T := Start[i];
    If Done.IndexOf(IntToStr(T.I_ObjectAddress)) < 0 Then
    Begin
      Done.Add(IntToStr(T.I_ObjectAddress));
      AddNeighbours(T, Cand);
      DelTrack(T, 'drc');
    End;
  End;
  { follow dangling chains }
  n := 0;
  While (Cand.Count > 0) And (n < 200) Do
  Begin
    T := Cand[0];
    Cand.Delete(0);
    { skip if already removed: check it still has a board }
    If Done.IndexOf(IntToStr(T.I_ObjectAddress)) < 0 Then
      If IsRouteLayer(T.Layer) And ((Not EndConnected(T, T.X1, T.Y1)) Or (Not EndConnected(T, T.X2, T.Y2))) Then
      Begin
        Done.Add(IntToStr(T.I_ObjectAddress));
        AddNeighbours(T, Cand);
        DelTrack(T, 'chain');
        n := n + 1;
      End;
  End;
  Log.Add('chain tracks removed: ' + IntToStr(n));
  Done.Free;
End;

Procedure MoveVia(V : IPCB_Via; dx, dy : Integer);
Var SIt : IPCB_SpatialIterator; T : IPCB_Track; tol, x, y : Integer;
Begin
  tol := MMsToCoord(0.01);
  x := V.X; y := V.Y;
  SIt := Board.SpatialIterator_Create;
  SIt.AddFilter_ObjectSet(MkSet(eTrackObject));
  SIt.AddFilter_LayerSet(AllLayers);
  SIt.AddFilter_Area(x - tol, y - tol, x + tol, y + tol);
  T := SIt.FirstPCBObject;
  While T <> Nil Do
  Begin
    If (NetName(T) = NetName(V)) And (Not T.InPolygon) Then
    Begin
      T.BeginModify;
      If (Abs(T.X1 - x) <= tol) And (Abs(T.Y1 - y) <= tol) Then Begin T.X1 := T.X1 + dx; T.Y1 := T.Y1 + dy; End;
      If (Abs(T.X2 - x) <= tol) And (Abs(T.Y2 - y) <= tol) Then Begin T.X2 := T.X2 + dx; T.Y2 := T.Y2 + dy; End;
      T.EndModify;
    End;
    T := SIt.NextPCBObject;
  End;
  Board.SpatialIterator_Destroy(SIt);
  V.BeginModify;
  V.MoveByXY(dx, dy);
  V.EndModify;
End;

Procedure MV(x, y, dx, dy : Double);
Var It : IPCB_BoardIterator; V : IPCB_Via; found : Boolean;
Begin
  found := False;
  It := Board.BoardIterator_Create;
  It.AddFilter_ObjectSet(MkSet(eViaObject));
  It.AddFilter_LayerSet(AllLayers);
  It.AddFilter_Method(eProcessAll);
  V := It.FirstPCBObject;
  While (V <> Nil) And (Not found) Do
  Begin
    If IsNear(V.X, x + OX) And IsNear(V.Y, y + OY) Then found := True
    Else V := It.NextPCBObject;
  End;
  Board.BoardIterator_Destroy(It);
  If found Then
  Begin
    MoveVia(V, MMsToCoord(dx), MMsToCoord(dy));
    EdgeCnt := EdgeCnt + 1;
  End
  Else Log.Add('edge via not found ' + FloatToStr(x) + ',' + FloatToStr(y));
End;

Procedure FixEdgeVias;
Begin
  EdgeCnt := 0;
  MV(-223.623, -433.491, -0.262, -0.262);
  MV(-223.623, -437.551, -0.262, 0);
  MV(-223.623, -441.611, -0.262, 0);
  MV(-223.623, -445.671, -0.262, 0);
  MV(-223.623, -449.741, -0.262, 0);
  MV(-223.623, -453.801, -0.262, 0);
  MV(-223.623, -457.861, -0.262, 0);
  MV(-223.623, -461.921, -0.262, 0);
  MV(-223.623, -465.981, -0.262, 0);
  MV(-223.623, -470.041, -0.262, 0);
  MV(-223.623, -474.111, -0.262, 0);
  MV(-223.623, -478.171, -0.262, 0);
  MV(-223.623, -482.231, -0.262, 0);
  MV(-223.623, -515.321, -0.262, 0);
  MV(-223.623, -517.881, -0.262, 0);
  MV(-223.623, -522.841, -0.262, 0);
  MV(-227.723, -433.491, 0, -0.262);
  MV(-231.223, -433.491, 0, -0.262);
  MV(-235.923, -433.491, 0, -0.262);
  MV(-238.823, -433.491, 0, -0.262);
  MV(-240.023, -539.091, 0, 0.262);
  MV(-244.123, -539.091, 0, 0.262);
  MV(-249.423, -539.091, 0, 0.262);
  MV(-252.323, -539.091, 0, 0.262);
  MV(-256.423, -539.091, 0, 0.262);
  MV(-260.523, -539.091, 0, 0.262);
  MV(-264.623, -539.091, 0, 0.262);
  MV(-268.723, -539.091, 0, 0.262);
  MV(-272.823, -539.091, 0, 0.262);
  MV(-276.923, -539.091, 0, 0.262);
  MV(-281.023, -539.091, 0, 0.262);
  MV(-285.123, -539.091, 0, 0.262);
  MV(-289.223, -539.091, 0, 0.262);
  MV(-293.323, -539.091, 0, 0.262);
  MV(-297.423, -539.091, 0, 0.262);
  MV(-301.523, -539.091, 0, 0.262);
  MV(-308.523, -539.091, 0, 0.262);
  MV(-317.213, -433.343, 0, -0.41);
  MV(-319.123, -539.091, 0, 0.262);
  MV(-319.245, -433.343, 0, -0.41);
  MV(-322.023, -539.091, 0, 0.262);
  MV(-322.039, -433.343, 0, -0.41);
  MV(-325.087, -433.343, 0, -0.41);
  MV(-326.123, -433.491, 0, -0.262);
  MV(-326.123, -539.091, 0, 0.262);
  MV(-328.008, -433.343, 0, -0.41);
  MV(-330.167, -436.01, 0.206, 0);
  MV(-330.167, -440.074, 0.206, 0);
  MV(-330.167, -449.345, 0.206, 0);
  MV(-330.167, -458.362, 0.206, 0);
  MV(-330.167, -477.031, 0.206, 0);
  MV(-330.192, -472.459, 0.231, 0);
  MV(-330.223, -433.491, 0.262, -0.262);
  MV(-330.223, -437.551, 0.262, 0);
  MV(-330.223, -441.611, 0.262, 0);
  MV(-330.223, -445.671, 0.262, 0);
  MV(-330.223, -453.801, 0.262, 0);
  MV(-330.223, -462.521, 0.262, 0);
  MV(-330.223, -470.041, 0.262, 0);
  MV(-330.223, -474.111, 0.262, 0);
  MV(-330.223, -539.091, 0.262, 0.262);
  MV(-330.294, -465.347, 0.333, 0);
  MV(-330.2, -444.246, 0.239, 0);
  Log.Add('edge vias moved: ' + IntToStr(EdgeCnt) + ' (expect 63)');
End;

Procedure FixHoleRule;
Var It : IPCB_BoardIterator; Rl : IPCB_Rule;
Begin
  It := Board.BoardIterator_Create;
  It.AddFilter_ObjectSet(MkSet(eRuleObject));
  It.AddFilter_LayerSet(AllLayers);
  It.AddFilter_Method(eProcessAll);
  Rl := It.FirstPCBObject;
  While Rl <> Nil Do
  Begin
    If Rl.RuleKind = eRule_MaxMinHoleSize Then
    Begin
      Rl.BeginModify;
      Rl.MaxLimit := MMsToCoord(3.0);
      Rl.EndModify;
      Log.Add('hole size rule ' + Rl.Name + ' max -> 3 mm');
    End;
    Rl := It.NextPCBObject;
  End;
  Board.BoardIterator_Destroy(It);
End;

Function TextConflicts(Tx : IPCB_Text; Comp : IPCB_Component) : Integer;
Var SIt : IPCB_SpatialIterator; O : IPCB_Primitive; R, B, OR_ : TCoordRect; g, gp, padL : Integer; ok : Boolean;
Begin
  Result := 0;
  R := Tx.BoundingRectangle;
  B := Board.BoardOutline.BoundingRectangle;
  If (R.Left < B.Left + MMsToCoord(0.5)) Or (R.Right > B.Right - MMsToCoord(0.5)) Or
     (R.Bottom < B.Bottom + MMsToCoord(0.5)) Or (R.Top > B.Top - MMsToCoord(0.5)) Then Result := Result + 10;
  g := MMsToCoord(0.27);
  gp := MMsToCoord(0.22);
  If Tx.Layer = eTopOverlay Then padL := eTopLayer Else padL := eBottomLayer;
  SIt := Board.SpatialIterator_Create;
  SIt.AddFilter_ObjectSet(MkSet(eTrackObject, eArcObject, eTextObject, ePadObject, eFillObject));
  SIt.AddFilter_LayerSet(AllLayers);
  SIt.AddFilter_Area(R.Left - g, R.Bottom - g, R.Right + g, R.Top + g);
  O := SIt.FirstPCBObject;
  While O <> Nil Do
  Begin
    If O.I_ObjectAddress <> Tx.I_ObjectAddress Then
    Begin
      ok := False;
      OR_ := O.BoundingRectangle;
      If O.ObjectId = ePadObject Then
      Begin
        If (O.Layer = eMultiLayer) Or (O.Layer = padL) Then
          ok := Not ((OR_.Right + gp < R.Left) Or (OR_.Left - gp > R.Right) Or (OR_.Top + gp < R.Bottom) Or (OR_.Bottom - gp > R.Top));
      End
      Else If O.Layer = Tx.Layer Then
      Begin
        If (O.ObjectId = eTextObject) And O.IsHidden Then ok := False
        Else ok := Not ((OR_.Right + g < R.Left) Or (OR_.Left - g > R.Right) Or (OR_.Top + g < R.Bottom) Or (OR_.Bottom - g > R.Top));
      End;
      If ok Then Result := Result + 1;
    End;
    O := SIt.NextPCBObject;
  End;
  Board.SpatialIterator_Destroy(SIt);
End;

Procedure OffsetSearch(Comp : IPCB_Component);
Var r, k, sx, sy, step, c : Integer; done_ : Boolean;
Begin
  step := MMsToCoord(0.25);
  Comp.NameAutoPosition := eAutoPos_Manual;
  done_ := False;
  For r := 1 To 10 Do
    If Not done_ Then
      For k := 0 To 7 Do
        If Not done_ Then
        Begin
          Case k Of
            0 : Begin sx := 0; sy := 1; End;
            1 : Begin sx := 0; sy := -1; End;
            2 : Begin sx := 1; sy := 0; End;
            3 : Begin sx := -1; sy := 0; End;
            4 : Begin sx := 1; sy := 1; End;
            5 : Begin sx := -1; sy := 1; End;
            6 : Begin sx := 1; sy := -1; End;
          Else Begin sx := -1; sy := -1; End;
          End;
          Comp.Name.BeginModify;
          Comp.Name.MoveByXY(sx * r * step, sy * r * step);
          Comp.Name.EndModify;
          c := TextConflicts(Comp.Name, Comp);
          If c = 0 Then
          Begin
            done_ := True;
            Log.Add('  offset ' + IntToStr(sx * r) + ',' + IntToStr(sy * r) + ' x0.25mm -> 0 conflicts');
          End
          Else
          Begin
            Comp.Name.BeginModify;
            Comp.Name.MoveByXY(-sx * r * step, -sy * r * step);
            Comp.Name.EndModify;
          End;
        End;
  If Not done_ Then Log.Add('  no conflict-free offset found');
End;

Function PosOf(p : Integer) : Integer;
Begin
  Case p Of
    0 : Result := eAutoPos_TopCenter;
    1 : Result := eAutoPos_BottomCenter;
    2 : Result := eAutoPos_CenterLeft;
    3 : Result := eAutoPos_CenterRight;
    4 : Result := eAutoPos_TopLeft;
    5 : Result := eAutoPos_TopRight;
    6 : Result := eAutoPos_BottomLeft;
  Else Result := eAutoPos_BottomRight;
  End;
End;

Procedure FixDesignators;
Var Names : TStringList; It : IPCB_BoardIterator; Comp : IPCB_Component; i, best, bestC, c, p : Integer;
    ox_, oy_, oldPos : Integer;
Begin
  Names := TStringList.Create;
  Names.CommaText := 'C6,R77,D17,J32';
  It := Board.BoardIterator_Create;
  It.AddFilter_ObjectSet(MkSet(eComponentObject));
  It.AddFilter_LayerSet(AllLayers);
  It.AddFilter_Method(eProcessAll);
  Comp := It.FirstPCBObject;
  While Comp <> Nil Do
  Begin
    If Names.IndexOf(Comp.Name.Text) >= 0 Then
    Begin
      ox_ := Comp.Name.XLocation; oy_ := Comp.Name.YLocation; oldPos := Comp.NameAutoPosition;
      bestC := TextConflicts(Comp.Name, Comp);
      best := -1;
      If bestC > 0 Then
        For p := 0 To 7 Do
        Begin
          Comp.ChangeNameAutoposition(PosOf(p));
          c := TextConflicts(Comp.Name, Comp);
          If c < bestC Then Begin bestC := c; best := p; End;
        End;
      If best >= 0 Then
      Begin
        Comp.ChangeNameAutoposition(PosOf(best));
        Log.Add('designator ' + Comp.Name.Text + ' -> autopos ' + IntToStr(best) + ' conflicts ' + IntToStr(bestC));
      End;
      If (best >= 0) And (bestC > 0) Then
        OffsetSearch(Comp)
      Else
      Begin
        If bestC > 0 Then
        Begin
          If oldPos <> eAutoPos_Manual Then Comp.ChangeNameAutoposition(oldPos)
          Else
          Begin
            Comp.NameAutoPosition := eAutoPos_Manual;
            Comp.Name.BeginModify;
            Comp.Name.XLocation := ox_; Comp.Name.YLocation := oy_;
            Comp.Name.EndModify;
          End;
        End;
        Log.Add('designator ' + Comp.Name.Text + ' unchanged, conflicts ' + IntToStr(bestC));
      End;
      Comp.Name.GraphicallyInvalidate;
    End;
    Comp := It.NextPCBObject;
  End;
  Board.BoardIterator_Destroy(It);
  Names.Free;
End;

Procedure RunStep(Name : String; Step : Integer);
Begin
  Try
    PCBServer.PreProcess;
    Case Step Of
      1 : FixAntennae;
      5 : FixDesignators;
    End;
    PCBServer.PostProcess;
  Except
    PCBServer.PostProcess;
    Log.Add('ERROR in ' + Name);
  End;
  Log.SaveToFile(ExtractFilePath(Board.FileName) + 'Scripts\fixdrc3_log.txt');
End;

Procedure FixDrcV2d;
Begin
  Board := PCBServer.GetCurrentPCBBoard;
  If Board = Nil Then Exit;
  OX := CoordToMMs(Board.XOrigin); OY := CoordToMMs(Board.YOrigin);
  Log := TStringList.Create;
  Log.Add('origin ' + FormatFloat('0.000', OX) + ',' + FormatFloat('0.000', OY) + ' (expected 336.423,550.291)');
  RunStep('antennae', 1);
  RunStep('designators', 5);
  Board.ViewManager_FullUpdate;
  Log.Add('done');
  Log.SaveToFile(ExtractFilePath(Board.FileName) + 'Scripts\fixdrc3_log.txt');
  Log.Free;
End;

{ FixDrcV2b: cleans DRC leftovers on the V2 main board. Does NOT save.
  1. removes net-antenna stubs (from DRC list) and the dangling chains behind them
  2. moves vias closer than 0.5 mm to the board edge inward (attached track ends follow)
  3. nudges one via for hole-to-hole
  4. sets Hole Size rule max to 3 mm (EC11 lugs 2.8 mm)
  5. re-positions designators that hit pads / other silk / board edge
  Log: Scripts\fixdrc_log.txt }

Var
  Board : IPCB_Board;
  Log : TStringList;
  OX, OY : Double;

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
      If TM(T, -231.974, -484.048, -231.013, -485.008) Or
         TM(T, -241.426, -505.515, -236.274, -510.667) Or
         TM(T, -242.566, -448.977, -241.522, -448.977) Or
         TM(T, -243.144, -462.568, -242.815, -462.239) Or
         TM(T, -244.889, -463.648, -244.301, -464.236) Or
         TM(T, -245.99, -461.61, -245.724, -461.345) Or
         TM(T, -246.034, -446.024, -244.475, -446.024) Or
         TM(T, -250.831, -476.053, -249.093, -477.791) Or
         TM(T, -263.271, -434.467, -262.763, -433.959) Or
         TM(T, -266.544, -463.794, -249.202, -463.794) Or
         TM(T, -271.544, -459.468, -270.025, -460.987) Or
         TM(T, -286.939, -436.231, -286.328, -436.842) Or
         TM(T, -309.837, -474.859, -309.831, -474.853) Then Start.Add(T);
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
    hit := (IsNear(V.X, -226.441 + OX) And IsNear(V.Y, -461.391 + OY)) Or
           (IsNear(V.X, -263.137 + OX) And IsNear(V.Y, -436.88 + OY)) Or
           (IsNear(V.X, -273.558 + OX) And IsNear(V.Y, -440.817 + OY)) Or
           (IsNear(V.X, -295.148 + OX) And IsNear(V.Y, -434.213 + OY));
    If hit Then Vias.Add(V);
    V := It.NextPCBObject;
  End;
  Board.BoardIterator_Destroy(It);
  Log.Add('antenna tracks matched: ' + IntToStr(Start.Count) + ' (expect 14), vias matched: ' + IntToStr(Vias.Count) + ' (expect 4)');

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

Procedure FixEdgeVias;
Var It : IPCB_BoardIterator; V : IPCB_Via; BR : TCoordRect; L : TInterfaceList; i, rad, want, dx, dy, c : Integer;
Begin
  BR := Board.BoardOutline.BoundingRectangle;
  Log.Add('board rect ' + C2S(BR.Left) + ',' + C2S(BR.Bottom) + ' .. ' + C2S(BR.Right) + ',' + C2S(BR.Top));
  want := MMsToCoord(0.55);
  L := TInterfaceList.Create;
  It := Board.BoardIterator_Create;
  It.AddFilter_ObjectSet(MkSet(eViaObject));
  It.AddFilter_LayerSet(AllLayers);
  It.AddFilter_Method(eProcessAll);
  V := It.FirstPCBObject;
  While V <> Nil Do
  Begin
    L.Add(V);
    V := It.NextPCBObject;
  End;
  Board.BoardIterator_Destroy(It);
  c := 0;
  For i := 0 To L.Count - 1 Do
  Begin
    V := L[i];
    rad := V.Size Div 2;
    dx := 0; dy := 0;
    If (V.X - rad - BR.Left) < want Then dx := want - (V.X - rad - BR.Left);
    If (BR.Right - V.X - rad) < want Then dx := -(want - (BR.Right - V.X - rad));
    If (V.Y - rad - BR.Bottom) < want Then dy := want - (V.Y - rad - BR.Bottom);
    If (BR.Top - V.Y - rad) < want Then dy := -(want - (BR.Top - V.Y - rad));
    If ((dx <> 0) Or (dy <> 0)) And (Abs(dx) < MMsToCoord(1.0)) And (Abs(dy) < MMsToCoord(1.0)) Then
    Begin
      Log.Add('edge via ' + NetName(V) + ' ' + C2S(V.X) + ',' + C2S(V.Y) + ' moved ' + C2S(dx) + ',' + C2S(dy));
      MoveVia(V, dx, dy);
      c := c + 1;
    End;
  End;
  Log.Add('edge vias moved: ' + IntToStr(c));
End;

Procedure FixHoleToHole;
Var It : IPCB_BoardIterator; V : IPCB_Via;
Begin
  It := Board.BoardIterator_Create;
  It.AddFilter_ObjectSet(MkSet(eViaObject));
  It.AddFilter_LayerSet(AllLayers);
  It.AddFilter_Method(eProcessAll);
  V := It.FirstPCBObject;
  While V <> Nil Do
  Begin
    If IsNear(V.X, -229.726 + OX) And IsNear(V.Y, -478.919 + OY) Then
    Begin
      Board.BoardIterator_Destroy(It);
      Log.Add('hole-to-hole via ' + NetName(V) + ' nudged');
      MoveVia(V, -MMsToCoord(0.01), -MMsToCoord(0.03));
      Exit;
    End;
    V := It.NextPCBObject;
  End;
  Board.BoardIterator_Destroy(It);
  Log.Add('hole-to-hole via NOT found');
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
    If Rl.RuleKind = eRule_HoleSize Then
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
  Names.CommaText := 'R117,C64,DS20,DS21,D16,D17,R121,R122,R119,R2,R8,R77,R78,C6,R93,J1';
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
      End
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
      2 : FixEdgeVias;
      3 : FixHoleToHole;
      4 : FixHoleRule;
      5 : FixDesignators;
    End;
    PCBServer.PostProcess;
  Except
    PCBServer.PostProcess;
    Log.Add('ERROR in ' + Name);
  End;
  Log.SaveToFile(ExtractFilePath(Board.FileName) + 'Scripts\fixdrc_log.txt');
End;

Procedure FixDrcV2b;
Begin
  Board := PCBServer.GetCurrentPCBBoard;
  If Board = Nil Then Exit;
  OX := CoordToMMs(Board.XOrigin); OY := CoordToMMs(Board.YOrigin);
  Log := TStringList.Create;
  Log.Add('origin ' + FormatFloat('0.000', OX) + ',' + FormatFloat('0.000', OY) + ' (expected 336.423,550.291)');
  RunStep('antennae', 1);
  RunStep('edge vias', 2);
  RunStep('hole-to-hole', 3);
  RunStep('hole rule', 4);
  RunStep('designators', 5);
  Board.ViewManager_FullUpdate;
  Log.Add('done');
  Log.SaveToFile(ExtractFilePath(Board.FileName) + 'Scripts\fixdrc_log.txt');
  Log.Free;
End;

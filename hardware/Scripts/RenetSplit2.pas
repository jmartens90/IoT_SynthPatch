{ RenetSplit (uses RenetGroups helpers): finds connected copper groups (free tracks/arcs/vias) on power nets,
  collects the nets of the pads each group touches. Group with exactly one pad net ->
  all its copper gets that net. Group with several pad nets -> only logged (real short).
  Does NOT save. Log: Scripts\renet2_log.txt }

Var
  Board : IPCB_Board;
  Log : TStringList;
  Visited : TStringList;
  s_ : String;

Function NetName(O : IPCB_Primitive) : String;
Begin
  If O.Net = Nil Then Result := '' Else Result := O.Net.Name;
End;

Function C2S(c : Integer) : String;
Begin
  Result := FormatFloat('0.000', CoordToMMs(c));
End;

Function Key(O : IPCB_Primitive) : String;
Begin
  Result := IntToStr(O.I_ObjectAddress);
End;

Function SegD(px, py, x1, y1, x2, y2 : Double) : Double;
Var dx, dy, t, L : Double;
Begin
  dx := x2 - x1; dy := y2 - y1;
  L := dx*dx + dy*dy;
  If L < 1 Then t := 0 Else t := ((px - x1)*dx + (py - y1)*dy) / L;
  If t < 0 Then t := 0;
  If t > 1 Then t := 1;
  Result := Sqrt(Sqr(px - (x1 + t*dx)) + Sqr(py - (y1 + t*dy)));
End;

Function IsSig(L : Integer) : Boolean;
Begin
  Result := (L = eTopLayer) Or (L = eBottomLayer) Or (L = eMidLayer1) Or (L = eMidLayer2);
End;

Function IsPwrNet(s : String) : Boolean;
Begin
  Result := (s = '+3.3') Or (s = '+3.3_BUCK') Or (s = '+5') Or (s = '+5_BUCK') Or (s = '+5_USB');
End;

Function Touch(A, B : IPCB_Primitive) : Boolean;
Var tol : Double;
Begin
  Result := False;
  tol := MMsToCoord(0.01);
  If A.ObjectId = eTrackObject Then
  Begin
    If B.ObjectId = eTrackObject Then
    Begin
      If A.Layer <> B.Layer Then Exit;
      Result := (SegD(A.X1, A.Y1, B.X1, B.Y1, B.X2, B.Y2) <= B.Width / 2 + tol) Or
                (SegD(A.X2, A.Y2, B.X1, B.Y1, B.X2, B.Y2) <= B.Width / 2 + tol) Or
                (SegD(B.X1, B.Y1, A.X1, A.Y1, A.X2, A.Y2) <= A.Width / 2 + tol) Or
                (SegD(B.X2, B.Y2, A.X1, A.Y1, A.X2, A.Y2) <= A.Width / 2 + tol);
    End
    Else If B.ObjectId = eViaObject Then
      Result := (Sqrt(Sqr(1.0*(A.X1 - B.X)) + Sqr(1.0*(A.Y1 - B.Y))) <= B.Size / 2 + tol) Or
                (Sqrt(Sqr(1.0*(A.X2 - B.X)) + Sqr(1.0*(A.Y2 - B.Y))) <= B.Size / 2 + tol);
  End
  Else If A.ObjectId = eViaObject Then
  Begin
    If B.ObjectId = eTrackObject Then Result := Touch(B, A);
  End;
End;

Procedure PadsAt(x, y : Integer; L : Integer; PN : TStringList; PD : TStringList);
Var SIt : IPCB_SpatialIterator; P : IPCB_Pad; tol, xs, ys, dx, dy, t : Integer; LL : Integer;
Begin
  tol := MMsToCoord(0.01);
  SIt := Board.SpatialIterator_Create;
  SIt.AddFilter_ObjectSet(MkSet(ePadObject));
  SIt.AddFilter_LayerSet(AllLayers);
  SIt.AddFilter_Area(x - tol, y - tol, x + tol, y + tol);
  P := SIt.FirstPCBObject;
  While P <> Nil Do
  Begin
    If ((P.Layer = eMultiLayer) Or (P.Layer = L) Or (L = -1)) And (NetName(P) <> '') Then
    Begin
      If P.Layer = eMultiLayer Then LL := eTopLayer Else LL := P.Layer;
      xs := P.XSizeOnLayer(LL); ys := P.YSizeOnLayer(LL);
      t := Round(P.Rotation);
      If (t Mod 180) = 90 Then Begin dx := xs; xs := ys; ys := dx; End;
      dx := Abs(x - P.X); dy := Abs(y - P.Y);
      If (dx <= xs Div 2 + tol) And (dy <= ys Div 2 + tol) Then
      Begin
        If PN.IndexOf(NetName(P)) < 0 Then PN.Add(NetName(P));
        If P.Component <> Nil Then s_ := P.Component.Name.Text + '-' + P.Name Else s_ := 'pad';
        If PD.IndexOf(s_ + '(' + NetName(P) + ')') < 0 Then PD.Add(s_ + '(' + NetName(P) + ')');
      End;
    End;
    P := SIt.NextPCBObject;
  End;
  Board.SpatialIterator_Destroy(SIt);
End;

Procedure DumpPads;
Var It : IPCB_BoardIterator; P : IPCB_Pad; d : String;
Begin
  It := Board.BoardIterator_Create;
  It.AddFilter_ObjectSet(MkSet(ePadObject));
  It.AddFilter_LayerSet(AllLayers);
  It.AddFilter_Method(eProcessAll);
  P := It.FirstPCBObject;
  While P <> Nil Do
  Begin
    If (P.Component <> Nil) And (((Pos(NetName(P), '+3.3 +3.3_BUCK +5 +5_BUCK') > 0) And (NetName(P) <> '')) Or (Pos(' ' + P.Component.Name.Text + ' ', ' C7 C8 C9 R2 IC1 J24 L1 C10 C11 J19 ') > 0)) Then
    Begin
      d := P.Component.Name.Text;
      Log.Add('PAD ' + d + '-' + P.Name + ' ' + NetName(P) + ' ' + C2S(P.X) + ',' + C2S(P.Y) + ' ' + Layer2String(P.Layer));
    End;
    P := It.NextPCBObject;
  End;
  Board.BoardIterator_Destroy(It);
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


Function PadNetsAt(x, y, L : Integer) : String;
Var PN, PD : TStringList;
Begin
  PN := TStringList.Create; PD := TStringList.Create;
  PadsAt(x, y, L, PN, PD);
  Result := PN.CommaText;
  PN.Free; PD.Free;
End;

Function ForeignAt(x, y, L : Integer; net : String) : Boolean;
Var PN, PD : TStringList; i : Integer;
Begin
  Result := False;
  PN := TStringList.Create; PD := TStringList.Create;
  PadsAt(x, y, L, PN, PD);
  For i := 0 To PN.Count - 1 Do
    If PN[i] <> net Then Result := True;
  PN.Free; PD.Free;
End;

{ true if A and B touch at a point that is not inside a pad of another net }
Function Link(A, B : IPCB_Primitive) : Boolean;
Var tol : Double; nA : String;
Begin
  Result := False;
  tol := MMsToCoord(0.01);
  nA := NetName(A);
  If (A.ObjectId = eTrackObject) And (B.ObjectId = eTrackObject) Then
  Begin
    If A.Layer <> B.Layer Then Exit;
    If (SegD(A.X1, A.Y1, B.X1, B.Y1, B.X2, B.Y2) <= B.Width / 2 + tol) And (Not ForeignAt(A.X1, A.Y1, A.Layer, nA)) Then Result := True;
    If (Not Result) And (SegD(A.X2, A.Y2, B.X1, B.Y1, B.X2, B.Y2) <= B.Width / 2 + tol) And (Not ForeignAt(A.X2, A.Y2, A.Layer, nA)) Then Result := True;
    If (Not Result) And (SegD(B.X1, B.Y1, A.X1, A.Y1, A.X2, A.Y2) <= A.Width / 2 + tol) And (Not ForeignAt(B.X1, B.Y1, A.Layer, nA)) Then Result := True;
    If (Not Result) And (SegD(B.X2, B.Y2, A.X1, A.Y1, A.X2, A.Y2) <= A.Width / 2 + tol) And (Not ForeignAt(B.X2, B.Y2, A.Layer, nA)) Then Result := True;
  End
  Else If (A.ObjectId = eTrackObject) And (B.ObjectId = eViaObject) Then
    Result := (Sqrt(Sqr(1.0*(A.X1 - B.X)) + Sqr(1.0*(A.Y1 - B.Y))) <= B.Size / 2 + tol) Or
              (Sqrt(Sqr(1.0*(A.X2 - B.X)) + Sqr(1.0*(A.Y2 - B.Y))) <= B.Size / 2 + tol)
  Else If (A.ObjectId = eViaObject) And (B.ObjectId = eTrackObject) Then
    Result := Link(B, A);
End;

Function OverlapsForeign(T : IPCB_Primitive; win : String) : Boolean;
Var SIt : IPCB_SpatialIterator; P : IPCB_Pad; R : TCoordRect;
Begin
  Result := False;
  If T.ObjectId <> eTrackObject Then Exit;
  R := T.BoundingRectangle;
  SIt := Board.SpatialIterator_Create;
  SIt.AddFilter_ObjectSet(MkSet(ePadObject));
  SIt.AddFilter_LayerSet(AllLayers);
  SIt.AddFilter_Area(R.Left, R.Bottom, R.Right, R.Top);
  P := SIt.FirstPCBObject;
  While (P <> Nil) And (Not Result) Do
  Begin
    If ((P.Layer = eMultiLayer) Or (P.Layer = T.Layer)) And (NetName(P) <> '') And (NetName(P) <> win) Then
      If Board.PrimPrimDistance(T, P) <= 0 Then
      Begin
        Result := True;
        If P.Component <> Nil Then Log.Add('   overlaps ' + P.Component.Name.Text + '-' + P.Name + ' (' + NetName(P) + ')');
      End;
    P := SIt.NextPCBObject;
  End;
  Board.SpatialIterator_Destroy(SIt);
End;

Procedure Split(Seed : IPCB_Primitive);
Var Q, G : TInterfaceList; PN, PD, CN, Cnt : TStringList; O, X : IPCB_Primitive; SIt : IPCB_SpatialIterator;
    R : TCoordRect; i, j, m, best, bestN, k : Integer; N : IPCB_Net; s, win, nm : String; tie : Boolean;
Begin
  Q := TInterfaceList.Create; G := TInterfaceList.Create;
  PN := TStringList.Create; PD := TStringList.Create; CN := TStringList.Create;
  Q.Add(Seed); Visited.Add(Key(Seed));
  While Q.Count > 0 Do
  Begin
    O := Q[0]; Q.Delete(0); G.Add(O);
    If CN.IndexOf(NetName(O)) < 0 Then CN.Add(NetName(O));
    If O.ObjectId = eTrackObject Then
    Begin
      PadsAt(O.X1, O.Y1, O.Layer, PN, PD);
      PadsAt(O.X2, O.Y2, O.Layer, PN, PD);
    End
    Else PadsAt(O.X, O.Y, -1, PN, PD);
    R := O.BoundingRectangle;
    m := MMsToCoord(0.5);
    SIt := Board.SpatialIterator_Create;
    SIt.AddFilter_ObjectSet(MkSet(eTrackObject, eViaObject));
    SIt.AddFilter_LayerSet(AllLayers);
    SIt.AddFilter_Area(R.Left - m, R.Bottom - m, R.Right + m, R.Top + m);
    X := SIt.FirstPCBObject;
    While X <> Nil Do
    Begin
      If (Not X.InPolygon) And (Not X.InComponent) And (Visited.IndexOf(Key(X)) < 0) Then
        If (X.ObjectId = eViaObject) Or IsSig(X.Layer) Then
          If Link(O, X) Then
          Begin
            Visited.Add(Key(X));
            Q.Add(X);
          End;
      X := SIt.NextPCBObject;
    End;
    Board.SpatialIterator_Destroy(SIt);
  End;
  If PN.Count = 0 Then Exit;
  If (PN.Count = 1) And (CN.Count = 1) And (CN[0] = PN[0]) Then Exit;
  { count distinct pads per net }
  Cnt := TStringList.Create;
  best := -1; bestN := 0; tie := False; win := '';
  For i := 0 To PN.Count - 1 Do
  Begin
    k := 0;
    For j := 0 To PD.Count - 1 Do
      If Pos('(' + PN[i] + ')', PD[j]) > 0 Then k := k + 1;
    Cnt.Add(PN[i] + '=' + IntToStr(k));
    If k > bestN Then Begin bestN := k; win := PN[i]; tie := False; End
    Else If k = bestN Then tie := True;
  End;
  s := IntToStr(G.Count) + ' objs, copper [' + CN.CommaText + '], pads [' + PD.CommaText + ']';
  If tie Then
  Begin
    If G.Count <= 3 Then
    Begin
      Log.Add('TIE, deleted: ' + s);
      For i := 0 To G.Count - 1 Do
      Begin
        O := G[i];
        If O.ObjectId = eTrackObject Then Board.RemovePCBObject(O);
      End;
    End
    Else Log.Add('TIE, left alone: ' + s);
    Exit;
  End;
  N := FindNet(win);
  If N = Nil Then Begin Log.Add('net not found ' + win); Exit; End;
  Log.Add('GROUP -> ' + win + ': ' + s);
  For i := 0 To G.Count - 1 Do
  Begin
    O := G[i];
    If (O.ObjectId = eTrackObject) And (ForeignAt(O.X1, O.Y1, O.Layer, win) Or ForeignAt(O.X2, O.Y2, O.Layer, win) Or OverlapsForeign(O, win)) Then
    Begin
      Log.Add('   cut ' + NetName(O) + ' ' + Layer2String(O.Layer) + ' ' + C2S(O.X1) + ',' + C2S(O.Y1) + ' ' + C2S(O.X2) + ',' + C2S(O.Y2) + ' pads ' + PadNetsAt(O.X1, O.Y1, O.Layer) + ' / ' + PadNetsAt(O.X2, O.Y2, O.Layer));
      Board.RemovePCBObject(O);
    End
    Else If NetName(O) <> win Then
    Begin
      O.BeginModify; O.Net := N; O.EndModify;
    End;
  End;
  Cnt.Free;
End;

Procedure RenetSplit2;
Var It : IPCB_BoardIterator; T : IPCB_Primitive; Seeds, Gone : TInterfaceList; i : Integer;
Begin
  Board := PCBServer.GetCurrentPCBBoard;
  If Board = Nil Then Exit;
  Log := TStringList.Create;
  Visited := TStringList.Create;
  Visited.Sorted := True;
  Seeds := TInterfaceList.Create;
  Gone := TInterfaceList.Create;
  It := Board.BoardIterator_Create;
  It.AddFilter_ObjectSet(MkSet(eTrackObject));
  It.AddFilter_LayerSet(AllLayers);
  It.AddFilter_Method(eProcessAll);
  T := It.FirstPCBObject;
  While T <> Nil Do
  Begin
    If (Not T.InPolygon) And (Not T.InComponent) And IsSig(T.Layer) And ((NetName(T) = '') Or (NetName(T) = '+12') Or IsPwrNet(NetName(T))) Then Seeds.Add(T);
    T := It.NextPCBObject;
  End;
  Board.BoardIterator_Destroy(It);
  Log.Add('seeds ' + IntToStr(Seeds.Count));
  { explicit: +3.3 stub that overlaps the +3.3_BUCK track at C11 }
  It := Board.BoardIterator_Create;
  It.AddFilter_ObjectSet(MkSet(eTrackObject));
  It.AddFilter_LayerSet(AllLayers);
  It.AddFilter_Method(eProcessAll);
  T := It.FirstPCBObject;
  While T <> Nil Do
  Begin
    If (Abs(CoordToMMs(T.X1) - 54.840) < 0.01) And (Abs(CoordToMMs(T.Y1) - 96.290) < 0.01) And (Abs(CoordToMMs(T.X2) - 56.642) < 0.01) Then Gone.Add(T);
    T := It.NextPCBObject;
  End;
  Board.BoardIterator_Destroy(It);
  PCBServer.PreProcess;
  Try
    Log.Add('explicit deletes ' + IntToStr(Gone.Count));
    For i := 0 To Gone.Count - 1 Do
    Begin
      T := Gone[i];
      Seeds.Remove(T);
      Board.RemovePCBObject(T);
    End;
    For i := 0 To Seeds.Count - 1 Do
    Begin
      T := Seeds[i];
      If Visited.IndexOf(Key(T)) < 0 Then Split(T);
      If (i Mod 500) = 0 Then Log.SaveToFile(ExtractFilePath(Board.FileName) + 'Scripts\renetsplit2_log.txt');
    End;
  Finally
    PCBServer.PostProcess;
  End;
  Board.ViewManager_FullUpdate;
  Log.Add('done');
  Log.SaveToFile(ExtractFilePath(Board.FileName) + 'Scripts\renetsplit2_log.txt');
  Log.Free;
End;

{ RenetGroups: finds connected copper groups (free tracks/arcs/vias) on power nets,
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
    If (P.Component <> Nil) And (Pos(NetName(P), '+3.3 +3.3_BUCK +5 +5_BUCK') > 0) And (NetName(P) <> '') Then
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

Procedure DoGroup(Seed : IPCB_Primitive; ApplyIt : Boolean);
Var Q, G : TInterfaceList; PN, PD, CN : TStringList; O, X : IPCB_Primitive; SIt : IPCB_SpatialIterator;
    R : TCoordRect; i, m : Integer; N : IPCB_Net; s : String;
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
          If Touch(O, X) Then
          Begin
            Visited.Add(Key(X));
            Q.Add(X);
          End;
      X := SIt.NextPCBObject;
    End;
    Board.SpatialIterator_Destroy(SIt);
  End;
  s := 'group ' + IntToStr(G.Count) + ' objs, copper nets [' + CN.CommaText + '], pad nets [' + PN.CommaText + '] at ' + C2S(Seed.X1) + ',' + C2S(Seed.Y1);
  If (PN.Count = 1) And ((CN.Count > 1) Or (CN[0] <> PN[0])) Then
  Begin
    N := FindNet(PN[0]);
    If (N <> Nil) And ApplyIt Then
    Begin
      For i := 0 To G.Count - 1 Do
      Begin
        O := G[i];
        If NetName(O) <> PN[0] Then
        Begin
          O.BeginModify; O.Net := N; O.EndModify;
        End;
      End;
      Log.Add('RENET -> ' + PN[0] + ': ' + s);
    End;
  End
  Else If PN.Count > 1 Then
  Begin
    Log.Add('SHORT (several pad nets): ' + s);
    Log.Add('   pads: ' + PD.CommaText);
    For i := 0 To G.Count - 1 Do
    Begin
      O := G[i];
      If O.ObjectId = eTrackObject Then
        Log.Add('   T ' + NetName(O) + ' ' + Layer2String(O.Layer) + ' ' + C2S(O.X1) + ',' + C2S(O.Y1) + ' ' + C2S(O.X2) + ',' + C2S(O.Y2))
      Else
        Log.Add('   V ' + NetName(O) + ' ' + C2S(O.X) + ',' + C2S(O.Y));
    End;
  End;
  Q.Free; G.Free; PN.Free; PD.Free; CN.Free;
End;

Procedure RenetGroups2;
Var It : IPCB_BoardIterator; T : IPCB_Track; Seeds : TInterfaceList; i : Integer;
Begin
  Board := PCBServer.GetCurrentPCBBoard;
  If Board = Nil Then Exit;
  Log := TStringList.Create;
  Visited := TStringList.Create;
  Visited.Sorted := True;
  Seeds := TInterfaceList.Create;
  It := Board.BoardIterator_Create;
  It.AddFilter_ObjectSet(MkSet(eTrackObject));
  It.AddFilter_LayerSet(AllLayers);
  It.AddFilter_Method(eProcessAll);
  T := It.FirstPCBObject;
  While T <> Nil Do
  Begin
    If (Not T.InPolygon) And (Not T.InComponent) And IsSig(T.Layer) And IsPwrNet(NetName(T)) Then Seeds.Add(T);
    T := It.NextPCBObject;
  End;
  Board.BoardIterator_Destroy(It);
  Log.Add('seeds ' + IntToStr(Seeds.Count));
  DumpPads;
  PCBServer.PreProcess;
  Try
    For i := 0 To Seeds.Count - 1 Do
    Begin
      T := Seeds[i];
      If Visited.IndexOf(Key(T)) < 0 Then DoGroup(T, True);
    End;
  Finally
    PCBServer.PostProcess;
  End;
  Board.ViewManager_FullUpdate;
  Log.Add('done');
  Log.SaveToFile(ExtractFilePath(Board.FileName) + 'Scripts\renet2_log.txt');
  Log.Free;
End;

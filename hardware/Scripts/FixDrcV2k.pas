{ FixDrcV2k: redo NetIC2_29 link at 0.2 mm, move +5 link from SIG_MID to PWR. Does NOT save. }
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


Procedure DelMatching;
Var It : IPCB_BoardIterator; T : IPCB_Track; L : TInterfaceList; i : Integer;
Begin
  L := TInterfaceList.Create;
  It := Board.BoardIterator_Create;
  It.AddFilter_ObjectSet(MkSet(eTrackObject));
  It.AddFilter_LayerSet(AllLayers);
  It.AddFilter_Method(eProcessAll);
  T := It.FirstPCBObject;
  While T <> Nil Do
  Begin
    If (Not T.InPolygon) And (Not T.InComponent) Then
    Begin
      If (T.Layer = eMidLayer1) And (NetName(T) = '+5') And (TM(T, -314.98, -479.592, -314.98, -476.637) Or TM(T, -314.98, -476.637, -311.664, -473.321)) Then L.Add(T);
      If (T.Layer = eBottomLayer) And (NetName(T) = 'NetIC2_29') And TM(T, -320.478, -451.288, -318.191, -453.575) Then L.Add(T);
    End;
    T := It.NextPCBObject;
  End;
  Board.BoardIterator_Destroy(It);
  Log.Add('matched for delete: ' + IntToStr(L.Count) + ' (expect 3)');
  For i := 0 To L.Count - 1 Do DelTrack(L.Items[i], 'redo');
  L.Free;
End;

Function PwrLayer : Integer;
Var SIt : IPCB_SpatialIterator; T : IPCB_Track; tol : Integer;
Begin
  Result := -1;
  tol := MMsToCoord(0.02);
  SIt := Board.SpatialIterator_Create;
  SIt.AddFilter_ObjectSet(MkSet(eTrackObject));
  SIt.AddFilter_LayerSet(AllLayers);
  SIt.AddFilter_Area(MMsToCoord(-314.98 + OX) - tol, MMsToCoord(-479.592 + OY) - tol, MMsToCoord(-314.98 + OX) + tol, MMsToCoord(-479.592 + OY) + tol);
  T := SIt.FirstPCBObject;
  While T <> Nil Do
  Begin
    If (NetName(T) = '+5') And (T.Layer <> eMidLayer1) And (Not T.InPolygon) Then Result := T.Layer;
    T := SIt.NextPCBObject;
  End;
  Board.SpatialIterator_Destroy(SIt);
End;

Procedure ReAdd;
Var w, L : Integer;
Begin
  AddTrk(-320.478, -451.288, -318.191, -453.575, eBottomLayer, MMsToCoord(0.2), 'NetIC2_29');
  L := PwrLayer;
  If L < 0 Then Begin Log.Add('PWR layer not found, +5 skipped'); Exit; End;
  Log.Add('PWR layer = ' + Layer2String(L));
  w := WidthAt(-314.98, -479.592, L);
  AddTrk(-314.98, -479.592, -314.98, -475.905, L, w, '+5');
  AddTrk(-314.98, -475.905, -312.031, -472.954, L, w, '+5');
End;

Procedure RunStep(Name : String; Step : Integer);
Begin
  Try
    PCBServer.PreProcess;
    Case Step Of
      1 : DelMatching;
      2 : ReAdd;
    End;
    PCBServer.PostProcess;
  Except
    PCBServer.PostProcess;
    Log.Add('ERROR in ' + Name);
  End;
  Log.SaveToFile(ExtractFilePath(Board.FileName) + 'Scripts\fixdrc10_log.txt');
End;

Procedure FixDrcV2k;
Begin
  Board := PCBServer.GetCurrentPCBBoard;
  If Board = Nil Then Exit;
  OX := CoordToMMs(Board.XOrigin); OY := CoordToMMs(Board.YOrigin);
  Log := TStringList.Create;
  RunStep('delete', 1);
  RunStep('readd', 2);
  Board.ViewManager_FullUpdate;
  Log.Add('done');
  Log.SaveToFile(ExtractFilePath(Board.FileName) + 'Scripts\fixdrc10_log.txt');
  Log.Free;
End;

{ FixCollV2: delete dead copper route, reroute IO40 on SIG_MID above J1 shells, fix J18/J1 silk. Does NOT save. }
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



Function VM(V : IPCB_Via; x, y : Double) : Boolean;
Begin
  Result := IsNear(V.X, x + OX) And IsNear(V.Y, y + OY);
End;

Function IsDead(T : IPCB_Track) : Boolean;
Var Hit : Boolean;
Begin
  Hit := False;
    If TM(T, -247.526, -466.064, -233.781, -466.064) Then Hit := True;
    If TM(T, -268.113, -466.158, -260.289, -466.158) Then Hit := True;
    If TM(T, -270.279, -463.992, -268.113, -466.158) Then Hit := True;
    If TM(T, -260.289, -466.158, -259.741, -465.610) Then Hit := True;
    If TM(T, -233.781, -466.064, -233.654, -465.937) Then Hit := True;
    If TM(T, -247.980, -465.610, -247.526, -466.064) Then Hit := True;
    If TM(T, -259.741, -465.610, -247.980, -465.610) Then Hit := True;
    If TM(T, -270.279, -463.992, -270.279, -463.804) Then Hit := True;
    If TM(T, -246.438, -476.115, -244.188, -476.115) Then Hit := True;
    If TM(T, -244.188, -476.115, -243.036, -477.266) Then Hit := True;
    If TM(T, -232.791, -476.631, -231.775, -475.615) Then Hit := True;
    If TM(T, -231.775, -475.615, -228.346, -475.615) Then Hit := True;
    If TM(T, -229.108, -474.853, -229.108, -455.571) Then Hit := True;
    If TM(T, -229.108, -455.571, -226.866, -453.329) Then Hit := True;
    If TM(T, -229.108, -474.853, -228.346, -475.615) Then Hit := True;
    If TM(T, -231.919, -464.202, -231.919, -452.230) Then Hit := True;
    If TM(T, -233.172, -450.977, -231.919, -452.230) Then Hit := True;
    If TM(T, -233.654, -465.937, -231.919, -464.202) Then Hit := True;
    If TM(T, -226.744, -453.329, -226.678, -453.263) Then Hit := True;
    If TM(T, -226.866, -453.329, -226.744, -453.329) Then Hit := True;
    If TM(T, -243.036, -477.266, -242.889, -477.414) Then Hit := True;
    If TM(T, -242.889, -477.414, -238.538, -477.414) Then Hit := True;
    If TM(T, -238.538, -477.414, -237.756, -476.631) Then Hit := True;
    If TM(T, -237.756, -476.631, -232.791, -476.631) Then Hit := True;
  Result := Hit;
End;

Function IsDeadVia(V : IPCB_Via) : Boolean;
Var Hit : Boolean;
Begin
  Hit := False;
    If VM(V, -233.654, -465.937) Then Hit := True;
    If VM(V, -243.036, -477.266) Then Hit := True;
    If VM(V, -232.791, -476.631) Then Hit := True;
    If VM(V, -228.346, -475.615) Then Hit := True;
  Result := Hit;
End;

Function IsOldIO40(T : IPCB_Track) : Boolean;
Begin
  Result := TM(T, -294.387, -441.071, -287.665, -434.349) Or TM(T, -287.665, -434.349, -281.327, -434.349) Or
            TM(T, -281.327, -434.349, -281.261, -434.415) Or TM(T, -281.261, -434.415, -278.161, -434.415) Or
            TM(T, -278.161, -434.415, -278.096, -434.349) Or TM(T, -278.096, -434.349, -273.127, -434.349) Or
            TM(T, -273.127, -434.349, -273.061, -434.415) Or TM(T, -273.061, -434.415, -264.385, -434.415) Or
            TM(T, -264.385, -434.415, -264.243, -434.273) Or TM(T, -264.243, -434.273, -256.937, -434.273);
End;

Procedure CleanCopper;
Var It : IPCB_BoardIterator; T : IPCB_Track; V : IPCB_Via; L : TInterfaceList; LV : TInterfaceList; i, nIO : Integer;
Begin
  L := TInterfaceList.Create; LV := TInterfaceList.Create; nIO := 0;
  It := Board.BoardIterator_Create;
  It.AddFilter_ObjectSet(MkSet(eTrackObject));
  It.AddFilter_LayerSet(AllLayers);
  It.AddFilter_Method(eProcessAll);
  T := It.FirstPCBObject;
  While T <> Nil Do
  Begin
    If (Not T.InComponent) And (Not T.InPolygon) And IsRouteLayer(T.Layer) Then
    Begin
      If (NetName(T) = '') And IsDead(T) Then L.Add(T);
      If (NetName(T) = 'IO40') And (T.Layer = eMidLayer1) And IsOldIO40(T) Then Begin L.Add(T); nIO := nIO + 1; End;
    End;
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
    If (NetName(V) = '') And IsDeadVia(V) Then LV.Add(V);
    V := It.NextPCBObject;
  End;
  Board.BoardIterator_Destroy(It);
  Log.Add('matched tracks ' + IntToStr(L.Count) + ' (expect 34: 24 dead + 10 IO40, IO40=' + IntToStr(nIO) + '), dead vias ' + IntToStr(LV.Count) + ' (expect 4)');
  For i := 0 To L.Count - 1 Do DelTrack(L.Items[i], 'clean');
  For i := 0 To LV.Count - 1 Do
  Begin
    V := LV.Items[i];
    Log.Add('del via ' + C2S(V.X) + ',' + C2S(V.Y));
    Board.RemovePCBObject(V);
  End;
  L.Free; LV.Free;
End;

Procedure NewIO40;
Var w : Integer;
Begin
  w := MMsToCoord(0.15);
  AddTrk(-294.387, -441.071, -286.366, -433.05, eMidLayer1, w, 'IO40');
  AddTrk(-286.366, -433.05, -263.0, -433.05, eMidLayer1, w, 'IO40');
  AddTrk(-263.0, -433.05, -261.777, -434.273, eMidLayer1, w, 'IO40');
  AddTrk(-261.777, -434.273, -256.937, -434.273, eMidLayer1, w, 'IO40');
End;

Function FindComp(s : String) : IPCB_Component;
Var It : IPCB_BoardIterator; C : IPCB_Component;
Begin
  Result := Nil;
  It := Board.BoardIterator_Create;
  It.AddFilter_ObjectSet(MkSet(eComponentObject));
  It.AddFilter_LayerSet(AllLayers);
  It.AddFilter_Method(eProcessAll);
  C := It.FirstPCBObject;
  While C <> Nil Do
  Begin
    If C.Name.Text = s Then Result := C;
    C := It.NextPCBObject;
  End;
  Board.BoardIterator_Destroy(It);
End;

Procedure SetEnd(T : IPCB_Track; oldx, oldy, nx, ny : Double);
Begin
  T.BeginModify;
  If IsNear(T.X1, oldx + OX) And IsNear(T.Y1, oldy + OY) Then Begin T.X1 := MMsToCoord(nx + OX); T.Y1 := MMsToCoord(ny + OY); End
  Else Begin T.X2 := MMsToCoord(nx + OX); T.Y2 := MMsToCoord(ny + OY); End;
  T.EndModify;
  T.GraphicallyInvalidate;
  Log.Add('silk end moved ' + FloatToStr(oldx) + ',' + FloatToStr(oldy) + ' -> ' + FloatToStr(nx) + ',' + FloatToStr(ny));
End;

Procedure FixSilk;
Var C : IPCB_Component; GI : IPCB_GroupIterator; T : IPCB_Track; L : TInterfaceList; i : Integer; N : IPCB_Track;
Begin
  L := TInterfaceList.Create;
  C := FindComp('J18');
  If C <> Nil Then
  Begin
    GI := C.GroupIterator_Create;
    GI.AddFilter_ObjectSet(MkSet(eTrackObject));
    T := GI.FirstPCBObject;
    While T <> Nil Do
    Begin
      If (T.Layer = eTopOverlay) And (TM(T, -285.835, -438.08, -275.774, -438.08) Or TM(T, -274.595, -438.08, -271.46, -438.08)) Then L.Add(T);
      T := GI.NextPCBObject;
    End;
    C.GroupIterator_Destroy(GI);
  End;
  C := FindComp('J1');
  If C <> Nil Then
  Begin
    GI := C.GroupIterator_Create;
    GI.AddFilter_ObjectSet(MkSet(eTrackObject));
    T := GI.FirstPCBObject;
    While T <> Nil Do
    Begin
      If (T.Layer = eBottomOverlay) And (TM(T, -274.727, -433.604, -274.727, -432.324) Or TM(T, -283.667, -433.604, -283.667, -432.324)) Then L.Add(T);
      T := GI.NextPCBObject;
    End;
    C.GroupIterator_Destroy(GI);
  End;
  Log.Add('silk matched ' + IntToStr(L.Count) + ' (expect 4)');
  For i := 0 To L.Count - 1 Do
  Begin
    T := L.Items[i];
    If TM(T, -285.835, -438.08, -275.774, -438.08) Then SetEnd(T, -285.835, -438.08, -282.867, -438.08)
    Else If TM(T, -274.595, -438.08, -271.46, -438.08) Then SetEnd(T, -274.595, -438.08, -274.227, -438.08)
    Else If IsNear(T.X1, -274.727 + OX) Then SetEnd(T, -274.727, -432.324, -274.727, -432.9)
    Else SetEnd(T, -283.667, -432.324, -283.667, -432.9);
  End;
  { free silk piece left of SH1 }
  N := PCBServer.PCBObjectFactory(eTrackObject, eNoDimension, eCreate_Default);
  N.X1 := MMsToCoord(-285.835 + OX); N.Y1 := MMsToCoord(-438.08 + OY);
  N.X2 := MMsToCoord(-284.167 + OX); N.Y2 := MMsToCoord(-438.08 + OY);
  N.Layer := eTopOverlay; N.Width := MMsToCoord(0.2);
  Board.AddPCBObject(N);
  PCBServer.SendMessageToRobots(Board.I_ObjectAddress, c_Broadcast, PCBM_BoardRegisteration, N.I_ObjectAddress);
  Log.Add('added silk -285.835..-284.167 y -438.08');
  L.Free;
End;

Procedure RunStep(Name : String; Step : Integer);
Begin
  Try
    PCBServer.PreProcess;
    Case Step Of
      1 : CleanCopper;
      2 : NewIO40;
      3 : FixSilk;
    End;
    PCBServer.PostProcess;
  Except
    PCBServer.PostProcess;
    Log.Add('ERROR in ' + Name);
  End;
  Log.SaveToFile(ExtractFilePath(Board.FileName) + 'Scripts\fixcoll_log.txt');
End;

Procedure FixCollV2;
Begin
  Board := PCBServer.GetCurrentPCBBoard;
  If Board = Nil Then Exit;
  OX := CoordToMMs(Board.XOrigin); OY := CoordToMMs(Board.YOrigin);
  Log := TStringList.Create;
  Log.Add('origin ' + FormatFloat('0.000', OX) + ',' + FormatFloat('0.000', OY));
  RunStep('clean', 1);
  RunStep('io40', 2);
  RunStep('silk', 3);
  Board.ViewManager_FullUpdate;
  Log.Add('done');
  Log.SaveToFile(ExtractFilePath(Board.FileName) + 'Scripts\fixcoll_log.txt');
  Log.Free;
End;

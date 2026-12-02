{ FixShortsV2: removes free tracks that touch a pad of another net (shorts),
  and tracks closer than 0.2 mm to a J1 / ENC1 pad of another net.
  Does NOT save. Log: Scripts\fixshorts_log.txt }

Function NetName(O : IPCB_Primitive) : String;
Begin
  If O.Net = Nil Then Result := '' Else Result := O.Net.Name;
End;

Function SameLayer(P : IPCB_Pad; T : IPCB_Track) : Boolean;
Begin
  Result := (P.Layer = eMultiLayer) Or (P.Layer = T.Layer);
End;

Procedure FixShortsV2;
Var
  Board : IPCB_Board;
  It, SIt : IPCB_BoardIterator;
  Trk : IPCB_Track;
  Pad : IPCB_Pad;
  Lst : TInterfaceList;
  Log : TStringList;
  R : TCoordRect;
  i : Integer;
  d : Integer;
  del : Boolean;
  cname, why : String;
  M : Integer;
Begin
  Board := PCBServer.GetCurrentPCBBoard;
  If Board = Nil Then Exit;
  M := 196850;
  Lst := TInterfaceList.Create;
  Log := TStringList.Create;
  It := Board.BoardIterator_Create;
  It.AddFilter_ObjectSet(MkSet(eTrackObject));
  It.AddFilter_LayerSet(AllLayers);
  It.AddFilter_Method(eProcessAll);
  Trk := It.FirstPCBObject;
  While Trk <> Nil Do
  Begin
    If (Not Trk.InComponent) And ((Trk.Layer = eTopLayer) Or (Trk.Layer = eBottomLayer) Or (Trk.Layer = eMidLayer1) Or (Trk.Layer = eMidLayer2) Or (Trk.Layer = eMidLayer3) Or (Trk.Layer = eMidLayer4)) Then
    Begin
      R := Trk.BoundingRectangle;
      SIt := Board.SpatialIterator_Create;
      SIt.AddFilter_ObjectSet(MkSet(ePadObject));
      SIt.AddFilter_LayerSet(AllLayers);
      SIt.AddFilter_Area(R.Left - M, R.Bottom - M, R.Right + M, R.Top + M);
      Pad := SIt.FirstPCBObject;
      del := False;
      why := '';
      While (Pad <> Nil) And (Not del) Do
      Begin
        If SameLayer(Pad, Trk) And (NetName(Pad) <> NetName(Trk)) Then
        Begin
          d := Board.PrimPrimDistance(Trk, Pad);
          cname := '';
          If Pad.Component <> Nil Then cname := Pad.Component.Name.Text;
          If d <= 0 Then
          Begin
            del := True; why := 'short';
          End
          Else If (d < 78740) And ((cname = 'J1') Or (cname = 'ENC1')) Then
          Begin
            del := True; why := 'clearance';
          End;
          If del Then
            Log.Add(why + ';' + cname + '-' + Pad.Name + ';pad net ' + NetName(Pad) + ';track net ' + NetName(Trk) + ';layer ' + Layer2String(Trk.Layer) + ';' +
              FloatToStr(CoordToMMs(Trk.X1)) + ',' + FloatToStr(CoordToMMs(Trk.Y1)) + ' ' + FloatToStr(CoordToMMs(Trk.X2)) + ',' + FloatToStr(CoordToMMs(Trk.Y2)));
        End;
        Pad := SIt.NextPCBObject;
      End;
      Board.SpatialIterator_Destroy(SIt);
      If del Then Lst.Add(Trk);
    End;
    Trk := It.NextPCBObject;
  End;
  Board.BoardIterator_Destroy(It);

  PCBServer.PreProcess;
  For i := 0 To Lst.Count - 1 Do
    Board.RemovePCBObject(Lst.Items[i]);
  PCBServer.PostProcess;
  Board.ViewManager_FullUpdate;
  Log.Insert(0, 'removed ' + IntToStr(Lst.Count) + ' tracks');
  Log.SaveToFile(ExtractFilePath(Board.FileName) + 'Scripts\fixshorts_log.txt');
  Log.Free;
End;

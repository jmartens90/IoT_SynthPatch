{ LedTracks2: delete dead vias/tracks and antennae left from the LED driver removal, narrow 2 LED_Q17 tracks to 0.2. Does NOT save. }
Var Board : IPCB_Board; Log : TStringList; OX, OY : Double;
Function IsNear(c : Integer; v : Double) : Boolean;
Begin Result := Abs(CoordToMMs(c) - v) < 0.006; End;
Function TM(T : IPCB_Track; x1, y1, x2, y2 : Double) : Boolean;
Begin
  Result := (IsNear(T.X1, x1 + OX) And IsNear(T.Y1, y1 + OY) And IsNear(T.X2, x2 + OX) And IsNear(T.Y2, y2 + OY)) Or
            (IsNear(T.X1, x2 + OX) And IsNear(T.Y1, y2 + OY) And IsNear(T.X2, x1 + OX) And IsNear(T.Y2, y1 + OY));
End;
Function VM(V : IPCB_Via; x, y : Double) : Boolean;
Begin Result := IsNear(V.X, x + OX) And IsNear(V.Y, y + OY); End;
Function DelT(T : IPCB_Track) : Boolean;
Begin
  Result := False;
  If T.Layer <> eBottomLayer Then Exit;
  If TM(T, -230.957, -512.008, -230.886, -511.937) Then Result := True;
  If TM(T, -231.55, -512.0, -230.957, -512.008) Then Result := True;
  If TM(T, -313.397, -507.873, -313.303, -507.873) Then Result := True;
  If TM(T, -242.428, -504.81, -240.988, -504.81) Then Result := True;
  If TM(T, -240.991, -504.813, -240.988, -504.81) Then Result := True;
  If TM(T, -318.7, -509.498, -311.564, -509.498) Then Result := True;
  If TM(T, -311.564, -509.498, -311.284, -509.778) Then Result := True;
  If TM(T, -311.284, -509.778, -310.034, -509.778) Then Result := True;
End;
Function NarrowT(T : IPCB_Track) : Boolean;
Begin
  Result := (T.Layer = eBottomLayer) And (TM(T, -236.5, -507.8, -232.6288, -507.7788) Or TM(T, -232.6288, -507.7788, -231.5884, -508.8194));
End;
Function DelV(V : IPCB_Via) : Boolean;
Begin
  Result := VM(V, -231.55, -512.0) Or VM(V, -239.113, -502.601) Or VM(V, -240.993, -508.751) Or VM(V, -251.913, -501.401) Or
            VM(V, -252.643, -508.731) Or VM(V, -263.683, -501.401) Or VM(V, -264.193, -508.731) Or VM(V, -277.353, -501.401) Or
            VM(V, -288.783, -505.621) Or VM(V, -299.083, -503.821) Or VM(V, -313.397, -507.873);
End;
Procedure LedTracks2;
Var It : IPCB_BoardIterator; O : IPCB_Primitive; LD, LN : TInterfaceList; i : Integer;
Begin
  Board := PCBServer.GetCurrentPCBBoard;
  If Board = Nil Then Exit;
  OX := CoordToMMs(Board.XOrigin); OY := CoordToMMs(Board.YOrigin);
  Log := TStringList.Create; LD := TInterfaceList.Create; LN := TInterfaceList.Create;
  PCBServer.PreProcess;
  Try
    It := Board.BoardIterator_Create;
    It.AddFilter_ObjectSet(MkSet(eTrackObject, eViaObject));
    It.AddFilter_LayerSet(AllLayers);
    It.AddFilter_Method(eProcessAll);
    O := It.FirstPCBObject;
    While O <> Nil Do
    Begin
      If (Not O.InComponent) And (Not O.InPolygon) Then
      Begin
        If O.ObjectId = eTrackObject Then
        Begin
          If DelT(O) Then LD.Add(O);
          If NarrowT(O) Then LN.Add(O);
        End
        Else If DelV(O) Then LD.Add(O);
      End;
      O := It.NextPCBObject;
    End;
    Board.BoardIterator_Destroy(It);
    Log.Add('delete ' + IntToStr(LD.Count) + ' (expect 19), narrow ' + IntToStr(LN.Count) + ' (expect 2)');
    For i := 0 To LD.Count - 1 Do Board.RemovePCBObject(LD.Items[i]);
    For i := 0 To LN.Count - 1 Do
    Begin
      O := LN.Items[i];
      O.BeginModify; O.Width := MMsToCoord(0.2); O.EndModify; O.GraphicallyInvalidate;
    End;
  Except
    Log.Add('ERROR');
  End;
  PCBServer.PostProcess;
  Board.ViewManager_FullUpdate;
  Log.Add('done');
  Log.SaveToFile(ExtractFilePath(Board.FileName) + 'Scripts\ledtracks2_log.txt');
  Log.Free; LD.Free; LN.Free;
End;

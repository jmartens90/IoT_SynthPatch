{ BicolorLeds: DAC_LFO - remove Q10-Q17 + R92-type (+5) + R94-type (pulldown), LED A -> LED_Qxx, K -> GND. Does NOT save. }
Var Doc : ISch_Document; Log : TStringList; Kill : TInterfaceList;

Function Mx(v : Integer) : Integer; Begin Result := MilsToCoord(v * 10); End;

Function At(lx, ly, x, y : Integer) : Boolean;
Begin
  Result := (Abs(CoordToMils(lx) - x*10) < 2) And (Abs(CoordToMils(ly) - y*10) < 2);
End;

Procedure AddW(x1, y1, x2, y2, x3, y3, x4, y4, n : Integer);
Var W : ISch_Wire;
Begin
  W := SchServer.SchObjectFactory(eWire, eCreate_GlobalCopy);
  W.Location := Point(Mx(x1), Mx(y1));
  W.InsertVertex := 1; W.SetState_Vertex(1, Point(Mx(x1), Mx(y1)));
  W.InsertVertex := 2; W.SetState_Vertex(2, Point(Mx(x2), Mx(y2)));
  If n >= 3 Then Begin W.InsertVertex := 3; W.SetState_Vertex(3, Point(Mx(x3), Mx(y3))); End;
  If n >= 4 Then Begin W.InsertVertex := 4; W.SetState_Vertex(4, Point(Mx(x4), Mx(y4))); End;
  W.SetState_LineWidth := eSmall;
  Doc.RegisterSchObjectInContainer(W);
  SchServer.RobotManager.SendMessage(Doc.I_ObjectAddress, c_BroadCast, SCHM_PrimitiveRegistration, W.I_ObjectAddress);
  Log.Add('wire ' + IntToStr(n) + ' pts from ' + IntToStr(x1) + ',' + IntToStr(y1));
End;

Function IsDes(s : String) : Boolean;
Begin
  Result := False;
  If (s = 'Q10') Or (s = 'R92') Or (s = 'R94') Or (s = 'Q11') Or (s = 'R93') Or (s = 'R95') Or (s = 'Q12') Or (s = 'R98') Or (s = 'R100') Or (s = 'Q13') Or (s = 'R99') Or (s = 'R101') Or (s = 'Q14') Or (s = 'R104') Or (s = 'R106') Or (s = 'Q15') Or (s = 'R105') Or (s = 'R107') Or (s = 'Q16') Or (s = 'R110') Or (s = 'R112') Or (s = 'Q17') Or (s = 'R111') Or (s = 'R113') Then Result := True;
End;

Function IsKillWire(W : ISch_Wire) : Boolean;
Begin
  Result := False;
  If W.VerticesCount <> 2 Then Exit;
  If (At(W.Vertex[1].X, W.Vertex[1].Y, 950, 1065) And At(W.Vertex[2].X, W.Vertex[2].Y, 940, 1065)) Or (At(W.Vertex[2].X, W.Vertex[2].Y, 950, 1065) And At(W.Vertex[1].X, W.Vertex[1].Y, 940, 1065)) Then Result := True;
  If (At(W.Vertex[1].X, W.Vertex[1].Y, 1460, 1065) And At(W.Vertex[2].X, W.Vertex[2].Y, 1450, 1065)) Or (At(W.Vertex[2].X, W.Vertex[2].Y, 1460, 1065) And At(W.Vertex[1].X, W.Vertex[1].Y, 1450, 1065)) Then Result := True;
  If (At(W.Vertex[1].X, W.Vertex[1].Y, 970, 850) And At(W.Vertex[2].X, W.Vertex[2].Y, 960, 850)) Or (At(W.Vertex[2].X, W.Vertex[2].Y, 970, 850) And At(W.Vertex[1].X, W.Vertex[1].Y, 960, 850)) Then Result := True;
  If (At(W.Vertex[1].X, W.Vertex[1].Y, 1470, 850) And At(W.Vertex[2].X, W.Vertex[2].Y, 1460, 850)) Or (At(W.Vertex[2].X, W.Vertex[2].Y, 1470, 850) And At(W.Vertex[1].X, W.Vertex[1].Y, 1460, 850)) Then Result := True;
  If (At(W.Vertex[1].X, W.Vertex[1].Y, 965, 595) And At(W.Vertex[2].X, W.Vertex[2].Y, 955, 595)) Or (At(W.Vertex[2].X, W.Vertex[2].Y, 965, 595) And At(W.Vertex[1].X, W.Vertex[1].Y, 955, 595)) Then Result := True;
  If (At(W.Vertex[1].X, W.Vertex[1].Y, 1460, 590) And At(W.Vertex[2].X, W.Vertex[2].Y, 1450, 590)) Or (At(W.Vertex[2].X, W.Vertex[2].Y, 1460, 590) And At(W.Vertex[1].X, W.Vertex[1].Y, 1450, 590)) Then Result := True;
  If (At(W.Vertex[1].X, W.Vertex[1].Y, 965, 360) And At(W.Vertex[2].X, W.Vertex[2].Y, 955, 360)) Or (At(W.Vertex[2].X, W.Vertex[2].Y, 965, 360) And At(W.Vertex[1].X, W.Vertex[1].Y, 955, 360)) Then Result := True;
  If (At(W.Vertex[1].X, W.Vertex[1].Y, 1465, 360) And At(W.Vertex[2].X, W.Vertex[2].Y, 1455, 360)) Or (At(W.Vertex[2].X, W.Vertex[2].Y, 1465, 360) And At(W.Vertex[1].X, W.Vertex[1].Y, 1455, 360)) Then Result := True;
End;

Function IsKillPort(P : ISch_PowerObject) : Boolean;
Begin
  Result := False;
  If (P.Text = '+5') And At(P.Location.X, P.Location.Y, 950, 1065) Then Result := True;
  If (P.Text = '+5') And At(P.Location.X, P.Location.Y, 1460, 1065) Then Result := True;
  If (P.Text = '+5') And At(P.Location.X, P.Location.Y, 970, 850) Then Result := True;
  If (P.Text = '+5') And At(P.Location.X, P.Location.Y, 1470, 850) Then Result := True;
  If (P.Text = '+5') And At(P.Location.X, P.Location.Y, 965, 595) Then Result := True;
  If (P.Text = '+5') And At(P.Location.X, P.Location.Y, 1460, 590) Then Result := True;
  If (P.Text = '+5') And At(P.Location.X, P.Location.Y, 965, 360) Then Result := True;
  If (P.Text = '+5') And At(P.Location.X, P.Location.Y, 1465, 360) Then Result := True;
  If (P.Text = 'GND') And At(P.Location.X, P.Location.Y, 695, 1045) Then Result := True;
  If (P.Text = 'GND') And At(P.Location.X, P.Location.Y, 1205, 1045) Then Result := True;
  If (P.Text = 'GND') And At(P.Location.X, P.Location.Y, 715, 830) Then Result := True;
  If (P.Text = 'GND') And At(P.Location.X, P.Location.Y, 1215, 830) Then Result := True;
  If (P.Text = 'GND') And At(P.Location.X, P.Location.Y, 710, 575) Then Result := True;
  If (P.Text = 'GND') And At(P.Location.X, P.Location.Y, 1205, 570) Then Result := True;
  If (P.Text = 'GND') And At(P.Location.X, P.Location.Y, 710, 340) Then Result := True;
  If (P.Text = 'GND') And At(P.Location.X, P.Location.Y, 1210, 340) Then Result := True;
End;

Procedure BicolorLeds;
Var It : ISch_Iterator; O : ISch_GraphicalObject; i : Integer; Path : String;
Begin
  Path := 'C:\Users\12502784\Documents\GITHUB\IoT_SynthPatch_V2\hardware\DAC_LFO.SchDoc';
  Client.ShowDocument(Client.OpenDocument('SCH', Path));
  Doc := SchServer.GetSchDocumentByPath(Path);
  If Doc = Nil Then Begin ShowMessage('DAC_LFO not found'); Exit; End;
  Log := TStringList.Create; Kill := TInterfaceList.Create;
  SchServer.ProcessControl.PreProcess(Doc, '');
  Try
    It := Doc.SchIterator_Create;
    It.AddFilter_ObjectSet(MkSet(eSchComponent, eWire, ePowerObject));
    O := It.FirstSchObject;
    While O <> Nil Do
    Begin
      If O.ObjectId = eSchComponent Then
      Begin
        If IsDes(O.Designator.Text) Then Begin Kill.Add(O); Log.Add('del comp ' + O.Designator.Text); End;
      End
      Else If O.ObjectId = eWire Then
      Begin
        If IsKillWire(O) Then Begin Kill.Add(O); Log.Add('del wire'); End;
      End
      Else If O.ObjectId = ePowerObject Then
      Begin
        If IsKillPort(O) Then Begin Kill.Add(O); Log.Add('del port ' + O.Text); End;
      End;
      O := It.NextSchObject;
    End;
    Doc.SchIterator_Destroy(It);
    Log.Add('kill count ' + IntToStr(Kill.Count) + ' (expect 24 comps + 8 wires + 16 ports = 48)');
    If Kill.Count = 48 Then
    Begin
      For i := 0 To Kill.Count - 1 Do
      Begin
        O := Kill.Items[i];
        Doc.RemoveSchObject(O);
        SchServer.RobotManager.SendMessage(Doc.I_ObjectAddress, c_BroadCast, SCHM_PrimitiveRegistration, O.I_ObjectAddress);
      End;
      AddW(795, 1065, 795, 1005, 0, 0, 0, 0, 2);
      AddW(870, 1065, 870, 1085, 765, 1085, 765, 1045, 4);
      AddW(1305, 1065, 1305, 1005, 0, 0, 0, 0, 2);
      AddW(1380, 1065, 1380, 1085, 1275, 1085, 1275, 1045, 4);
      AddW(815, 850, 815, 790, 0, 0, 0, 0, 2);
      AddW(890, 850, 890, 870, 785, 870, 785, 830, 4);
      AddW(1315, 850, 1315, 790, 0, 0, 0, 0, 2);
      AddW(1390, 850, 1390, 870, 1285, 870, 1285, 830, 4);
      AddW(810, 595, 810, 535, 0, 0, 0, 0, 2);
      AddW(885, 595, 885, 615, 780, 615, 780, 575, 4);
      AddW(1305, 590, 1305, 530, 0, 0, 0, 0, 2);
      AddW(1380, 590, 1380, 610, 1275, 610, 1275, 570, 4);
      AddW(810, 360, 810, 300, 0, 0, 0, 0, 2);
      AddW(885, 360, 885, 380, 780, 380, 780, 340, 4);
      AddW(1310, 360, 1310, 300, 0, 0, 0, 0, 2);
      AddW(1385, 360, 1385, 380, 1280, 380, 1280, 340, 4);
    End
    Else Log.Add('count mismatch, nothing changed');
  Except
    Log.Add('ERROR');
  End;
  SchServer.ProcessControl.PostProcess(Doc, '');
  Doc.GraphicallyInvalidate;
  Log.Add('done');
  Log.SaveToFile('C:\Users\12502784\Documents\GITHUB\IoT_SynthPatch_V2\hardware\Scripts\bicolor_log.txt');
  Log.Free; Kill.Free;
End;

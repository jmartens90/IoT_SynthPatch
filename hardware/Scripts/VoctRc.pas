{ VoctRc: DAC_VOCT - add 1K + 10nF C0G RC on DAC8562 VOUTA/VOUTB before ports VOCT_A/B. Does NOT save. }
Var Doc : ISch_Document; Log : TStringList;

Function Mx(v : Integer) : Integer; Begin Result := MilsToCoord(v * 10); End;
Function At(lx, ly, x, y : Integer) : Boolean;
Begin Result := (Abs(CoordToMils(lx) - x*10) < 2) And (Abs(CoordToMils(ly) - y*10) < 2); End;

Procedure Reg(O : ISch_GraphicalObject);
Begin
  SchServer.RobotManager.SendMessage(Doc.I_ObjectAddress, c_BroadCast, SCHM_PrimitiveRegistration, O.I_ObjectAddress);
End;

Procedure AddW(x1, y1, x2, y2 : Integer);
Var W : ISch_Wire;
Begin
  W := SchServer.SchObjectFactory(eWire, eCreate_GlobalCopy);
  W.Location := Point(Mx(x1), Mx(y1));
  W.InsertVertex := 1; W.SetState_Vertex(1, Point(Mx(x1), Mx(y1)));
  W.InsertVertex := 2; W.SetState_Vertex(2, Point(Mx(x2), Mx(y2)));
  W.SetState_LineWidth := eSmall;
  Doc.RegisterSchObjectInContainer(W); Reg(W);
End;

Procedure AddLabel(x, y : Integer; s : String);
Var L : ISch_NetLabel;
Begin
  L := SchServer.SchObjectFactory(eNetlabel, eCreate_GlobalCopy);
  L.Location := Point(Mx(x), Mx(y));
  L.Text := s;
  Doc.RegisterSchObjectInContainer(L); Reg(L);
End;

Procedure SetParam(C : ISch_Component; nm, val : String);
Var It : ISch_Iterator; P : ISch_Parameter;
Begin
  It := C.SchIterator_Create;
  It.AddFilter_ObjectSet(MkSet(eParameter));
  P := It.FirstSchObject;
  While P <> Nil Do
  Begin
    If P.Name = nm Then P.Text := val;
    P := It.NextSchObject;
  End;
  C.SchIterator_Destroy(It);
End;

Procedure AddComp(Tpl : ISch_Component; x, y : Integer; des, cmt, uid : String; isCap : Boolean);
Var C : ISch_Component;
Begin
  C := Tpl.Replicate;
  Doc.AddSchObject(C);
  C.MoveToXY(Mx(x), Mx(y));
  C.Designator.Text := des;
  C.Comment.Text := cmt;
  C.UniqueId := uid;
  If isCap Then
  Begin
    SetParam(C, 'Manufacturer', 'Murata');
    SetParam(C, 'Part Number', 'GRM2165C1H103JA01D');
    C.ComponentDescription := 'CAP CER 10nF 50V C0G 0805';
  End
  Else C.ComponentDescription := 'RES 1K OHM 1% 1/8W 0805';
  Reg(C);
  Log.Add('added ' + des + ' at ' + IntToStr(x) + ',' + IntToStr(y));
End;

Procedure AddGnd(Tpl : ISch_PowerObject; x, y : Integer);
Var G : ISch_PowerObject;
Begin
  G := Tpl.Replicate;
  Doc.AddSchObject(G);
  G.Location := Point(Mx(x), Mx(y));
  Reg(G);
End;

Procedure VoctRc;
Var It : ISch_Iterator; O : ISch_GraphicalObject; Path : String; R19, C28 : ISch_Component; Gnd : ISch_PowerObject;
    WA, WB, PA, PB : ISch_GraphicalObject;
Begin
  Path := 'C:\Users\12502784\Documents\GITHUB\IoT_SynthPatch_V2\hardware\DAC_VOCT.SchDoc';
  Client.ShowDocument(Client.OpenDocument('SCH', Path));
  Doc := SchServer.GetSchDocumentByPath(Path);
  If Doc = Nil Then Begin ShowMessage('DAC_VOCT not found'); Exit; End;
  Log := TStringList.Create;
  R19 := Nil; C28 := Nil; Gnd := Nil; WA := Nil; WB := Nil; PA := Nil; PB := Nil;
  SchServer.ProcessControl.PreProcess(Doc, '');
  Try
    It := Doc.SchIterator_Create;
    It.AddFilter_ObjectSet(MkSet(eSchComponent, eWire, ePowerObject, ePort));
    O := It.FirstSchObject;
    While O <> Nil Do
    Begin
      If O.ObjectId = eSchComponent Then
      Begin
        If O.Designator.Text = 'R19' Then R19 := O;
        If O.Designator.Text = 'C28' Then C28 := O;
      End
      Else If O.ObjectId = eWire Then
      Begin
        If O.VerticesCount = 2 Then
        Begin
          If (At(O.Vertex[1].X, O.Vertex[1].Y, 510, 380) And At(O.Vertex[2].X, O.Vertex[2].Y, 450, 380)) Then WA := O;
          If (At(O.Vertex[1].X, O.Vertex[1].Y, 510, 370) And At(O.Vertex[2].X, O.Vertex[2].Y, 450, 370)) Then WB := O;
        End;
      End
      Else If O.ObjectId = ePowerObject Then
      Begin
        If (O.Text = 'GND') And At(O.Location.X, O.Location.Y, 845, 340) Then Gnd := O;
      End
      Else If O.ObjectId = ePort Then
      Begin
        If O.Name = 'VOCT_A' Then PA := O;
        If O.Name = 'VOCT_B' Then PB := O;
      End;
      O := It.NextSchObject;
    End;
    Doc.SchIterator_Destroy(It);
    If (R19 = Nil) Or (C28 = Nil) Or (Gnd = Nil) Or (WA = Nil) Or (WB = Nil) Or (PA = Nil) Or (PB = Nil) Then
      Log.Add('missing object, nothing changed')
    Else
    Begin
      Doc.RemoveSchObject(WA); Reg(WA);
      Doc.RemoveSchObject(WB); Reg(WB);
      SchServer.RobotManager.SendMessage(PA.I_ObjectAddress, c_BroadCast, SCHM_BeginModify, c_NoEventData);
      PA.Location := Point(Mx(230), Mx(470));
      SchServer.RobotManager.SendMessage(PA.I_ObjectAddress, c_BroadCast, SCHM_EndModify, c_NoEventData);
      SchServer.RobotManager.SendMessage(PB.I_ObjectAddress, c_BroadCast, SCHM_BeginModify, c_NoEventData);
      PB.Location := Point(Mx(230), Mx(540));
      SchServer.RobotManager.SendMessage(PB.I_ObjectAddress, c_BroadCast, SCHM_EndModify, c_NoEventData);
      { DAC pins to labels }
      AddW(510, 380, 470, 380); AddLabel(475, 380, 'VOCT_A_DAC');
      AddW(510, 370, 470, 370); AddLabel(475, 370, 'VOCT_B_DAC');
      { channel A, row y=470 }
      AddComp(R19, 420, 470, 'R123', '1K', 'RCVOCTRA', False);
      AddComp(C28, 320, 450, 'C93', '10nF', 'RCVOCTCA', True);
      AddGnd(Gnd, 330, 440);
      AddW(420, 470, 460, 470); AddLabel(425, 470, 'VOCT_A_DAC');
      AddW(300, 470, 330, 470); AddW(330, 470, 350, 470);
      { channel B, row y=540 }
      AddComp(R19, 420, 540, 'R124', '1K', 'RCVOCTRB', False);
      AddComp(C28, 320, 520, 'C94', '10nF', 'RCVOCTCB', True);
      AddGnd(Gnd, 330, 510);
      AddW(420, 540, 460, 540); AddLabel(425, 540, 'VOCT_B_DAC');
      AddW(300, 540, 330, 540); AddW(330, 540, 350, 540);
      Log.Add('ok');
    End;
  Except
    Log.Add('ERROR');
  End;
  SchServer.ProcessControl.PostProcess(Doc, '');
  Doc.GraphicallyInvalidate;
  Log.Add('done');
  Log.SaveToFile('C:\Users\12502784\Documents\GITHUB\IoT_SynthPatch_V2\hardware\Scripts\voctrc_log.txt');
  Log.Free;
End;

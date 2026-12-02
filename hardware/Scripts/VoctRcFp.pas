{ VoctRcFp: re-link footprints of R123/R124/C93/C94 on DAC_VOCT to IoT_SYNTHPATCH.PcbLib. Does NOT save. }
Var Doc : ISch_Document; Log : TStringList;
Procedure FixFp(C : ISch_Component; fp : String);
Var It : ISch_Iterator; Im, NewIm : ISch_Implementation; L : TInterfaceList; i : Integer;
Begin
  L := TInterfaceList.Create;
  It := C.SchIterator_Create;
  It.AddFilter_ObjectSet(MkSet(eImplementation));
  Im := It.FirstSchObject;
  While Im <> Nil Do
  Begin
    Log.Add(C.Designator.Text + ' had impl ' + Im.ModelName + ' type ' + Im.ModelType + ' links ' + IntToStr(Im.DatafileLinkCount));
    If Im.ModelType = 'PCBLIB' Then L.Add(Im);
    Im := It.NextSchObject;
  End;
  C.SchIterator_Destroy(It);
  For i := 0 To L.Count - 1 Do C.RemoveSchImplementation(L.Items[i]);
  NewIm := C.AddSchImplementation;
  NewIm.ClearAllDatafileLinks;
  NewIm.ModelName := fp;
  NewIm.ModelType := 'PCBLIB';
  NewIm.Description := fp;
  NewIm.AddDataFileLink(fp, 'IoT_SYNTHPATCH.PcbLib', 'PCBLIB');
  NewIm.IsCurrent := True;
  Log.Add(C.Designator.Text + ' -> ' + fp);
End;
Procedure VoctRcFp;
Var It : ISch_Iterator; O : ISch_Component; Path : String;
Begin
  Path := 'C:\Users\12502784\Documents\GITHUB\IoT_SynthPatch_V2\hardware\DAC_VOCT.SchDoc';
  Doc := SchServer.GetSchDocumentByPath(Path);
  If Doc = Nil Then Begin ShowMessage('DAC_VOCT not open'); Exit; End;
  Log := TStringList.Create;
  SchServer.ProcessControl.PreProcess(Doc, '');
  Try
    It := Doc.SchIterator_Create;
    It.AddFilter_ObjectSet(MkSet(eSchComponent));
    O := It.FirstSchObject;
    While O <> Nil Do
    Begin
      If (O.Designator.Text = 'R123') Or (O.Designator.Text = 'R124') Then FixFp(O, 'FP-RN73R2A-IPC_A');
      If (O.Designator.Text = 'C93') Or (O.Designator.Text = 'C94') Then FixFp(O, 'CAPC2013X145X48NL20T23');
      If (O.Designator.Text = 'R19') Or (O.Designator.Text = 'C28') Then
      Begin
        Log.Add('template ' + O.Designator.Text);
      End;
      O := It.NextSchObject;
    End;
    Doc.SchIterator_Destroy(It);
  Except
    Log.Add('ERROR');
  End;
  SchServer.ProcessControl.PostProcess(Doc, '');
  Log.Add('done');
  Log.SaveToFile('C:\Users\12502784\Documents\GITHUB\IoT_SynthPatch_V2\hardware\Scripts\voctrcfp_log.txt');
  Log.Free;
End;

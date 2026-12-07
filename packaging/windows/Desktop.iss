#ifndef AppVersion
  #error AppVersion is required
#endif
#ifndef PayloadDir
  #error PayloadDir is required
#endif
#ifndef OutputPath
  #error OutputPath is required
#endif

[Setup]
AppId=SameRoomVoice.Desktop
AppName=SameRoomVoice
AppVersion={#AppVersion}
AppPublisher=SameRoomVoice
DefaultDirName={localappdata}\Programs\SameRoomVoice
DefaultGroupName=SameRoomVoice
DisableDirPage=yes
DisableProgramGroupPage=yes
OutputDir={#OutputPath}
OutputBaseFilename=Setup-SameRoomVoice
ArchitecturesAllowed=x64os
ArchitecturesInstallIn64BitMode=x64os
MinVersion=10.0.17763
PrivilegesRequired=lowest
UninstallDisplayIcon={app}\SameRoomVoice.exe
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
AppMutex=SameRoomVoice.Desktop.Running
CloseApplications=no
RestartApplications=no
Uninstallable=yes

[Tasks]
Name: "autostart"; Description: "Start SameRoomVoice when I sign in"; Flags: unchecked

[Files]
Source: "{#PayloadDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Registry]
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "SameRoomVoice.Desktop"; ValueData: """{app}\SameRoomVoice.exe"" --startup"; Tasks: autostart; Flags: uninsdeletevalue

[Icons]
Name: "{group}\SameRoomVoice"; Filename: "{app}\SameRoomVoice.exe"
Name: "{group}\Uninstall SameRoomVoice"; Filename: "{uninstallexe}"

[Run]
Filename: "{app}\SameRoomVoice.exe"; Description: "Launch SameRoomVoice"; Flags: nowait postinstall skipifsilent

[Code]
procedure CurStepChanged(CurStep: TSetupStep);
begin
  if (CurStep = ssDone) and not WizardIsTaskSelected('autostart') then
    RegDeleteValue(HKCU, 'Software\Microsoft\Windows\CurrentVersion\Run', 'SameRoomVoice.Desktop');
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  Code: Integer;
  Args: String;
begin
  if CurUninstallStep = usUninstall then
  begin
    if UninstallSilent then
      Args := '--desktop-uninstall-silent'
    else
      Args := '--desktop-uninstall';
    if not Exec(ExpandConstant('{app}\SameRoomVoice.exe'), Args,
        ExpandConstant('{app}'), SW_SHOWNORMAL, ewWaitUntilTerminated, Code) then
    begin
      MsgBox('Could not start cleanup. Close SameRoomVoice and retry.', mbError, MB_OK);
      Abort;
    end;
    if Code <> 0 then
    begin
      if Code <> 2 then
        MsgBox('Cleanup could not finish. Close SameRoomVoice, check recording defaults, and retry.', mbError, MB_OK);
      Abort;
    end;
  end;
end;

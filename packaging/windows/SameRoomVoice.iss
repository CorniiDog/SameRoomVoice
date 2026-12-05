#ifndef AppVersion
  #error AppVersion is required
#endif
#ifndef PayloadDir
  #error PayloadDir must point to the validated native application and driver payload
#endif
#ifndef OutputPath
  #error OutputPath is required
#endif

[Setup]
AppId=SameRoomVoice.Native
AppName=SameRoomVoice
AppVersion={#AppVersion}
AppPublisher=SameRoomVoice
DefaultDirName={autopf}\SameRoomVoice
DisableDirPage=yes
DefaultGroupName=SameRoomVoice
DisableProgramGroupPage=yes
OutputDir={#OutputPath}
OutputBaseFilename=SameRoomVoice-Setup-{#AppVersion}-x64
ArchitecturesAllowed=x64os
ArchitecturesInstallIn64BitMode=x64os
MinVersion=10.0.22000
PrivilegesRequired=admin
UninstallDisplayIcon={app}\SameRoomVoice.exe
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
CloseApplications=no
RestartApplications=no
SetupMutex=SameRoomVoice.Native.Setup
Uninstallable=yes

[Tasks]
Name: "autostart"; Description: "Start SameRoomVoice automatically when signing in to Windows (all users)"; GroupDescription: "Startup:";

[Files]
Source: "{#PayloadDir}\app\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#PayloadDir}\driver\SameRoomVoiceAudio.inf"; DestDir: "{app}\driver"; Flags: ignoreversion
Source: "{#PayloadDir}\driver\SameRoomVoiceAudio.sys"; DestDir: "{app}\driver"; Flags: ignoreversion
Source: "{#PayloadDir}\driver\SameRoomVoiceAudio.cat"; DestDir: "{app}\driver"; Flags: ignoreversion
Source: "{#PayloadDir}\srv_driver_setup.exe"; DestDir: "{app}\driver"; Flags: ignoreversion
Source: "{tmp}\srv-driver-state.txt"; DestDir: "{app}\driver"; ExternalSize: 64; Flags: external ignoreversion

[Registry]
Root: HKLM64; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "SameRoomVoice"; ValueData: """{app}\SameRoomVoice.exe"" --startup"; Tasks: autostart; Flags: uninsdeletevalue

[Icons]
Name: "{group}\SameRoomVoice"; Filename: "{app}\SameRoomVoice.exe"
Name: "{group}\Uninstall SameRoomVoice"; Filename: "{uninstallexe}"

[Code]
var
  DriverInstalled: Boolean;
  InstallFinished: Boolean;
  DriverNeedsRestart: Boolean;
  RemoveNeedsRestart: Boolean;

#ifdef CompileOnly
function InitializeSetup: Boolean;
begin
  Result := False;
end;
#endif

function DriverCommand(const Action, Directory, Journal: String; var ResultCode: Integer): Boolean;
begin
  Result := Exec(Directory + '\srv_driver_setup.exe',
    Action + ' "' + Directory + '\SameRoomVoiceAudio.inf" "' + Journal + '"',
    Directory, SW_HIDE, ewWaitUntilTerminated, ResultCode);
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  Code: Integer;
  TempDirectory: String;
begin
  Result := '';
  if DriverInstalled then
    Exit;
  if CompareText(ExpandConstant('{app}'), ExpandConstant('{autopf}\SameRoomVoice')) <> 0 then
  begin
    Result := 'Native driver installation requires the protected default Program Files directory.';
    Exit;
  end;
  if RegValueExists(HKLM64, 'Software\Microsoft\Windows\CurrentVersion\Run', 'SameRoomVoice') or
     FileExists(ExpandConstant('{app}\SameRoomVoice.exe')) or
     FileExists(ExpandConstant('{app}\driver\srv-driver-state.txt')) or
     RegKeyExists(HKLM64, 'Software\Microsoft\Windows\CurrentVersion\Uninstall\SameRoomVoice.Native_is1') then
  begin
    Result := 'An existing SameRoomVoice installation was found. Exit and uninstall it first. In-place upgrade and repair are not yet supported.';
    Exit;
  end;

  TempDirectory := ExpandConstant('{tmp}');
  ExtractTemporaryFile('srv_driver_setup.exe');
  ExtractTemporaryFile('SameRoomVoiceAudio.inf');
  ExtractTemporaryFile('SameRoomVoiceAudio.sys');
  ExtractTemporaryFile('SameRoomVoiceAudio.cat');

  if not DriverCommand('install', TempDirectory, TempDirectory + '\srv-driver-state.txt', Code) then
  begin
    Result := 'Could not start the native driver installer.';
    Exit;
  end;
  if (Code <> 0) and (Code <> 3010) then
  begin
    Result := 'Native driver installation failed. Exit SameRoomVoice in all sessions and check the SetupAPI log. No third-party audio cable will be installed.';
    Exit;
  end;
  DriverInstalled := True;
  DriverNeedsRestart := Code = 3010;
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if CurStep = ssDone then
    InstallFinished := True;
end;

function NeedRestart: Boolean;
begin
  Result := DriverNeedsRestart;
end;

procedure DeinitializeSetup;
var
  Code: Integer;
  TempDirectory: String;
begin
  TempDirectory := ExpandConstant('{tmp}');
  if not InstallFinished and FileExists(TempDirectory + '\srv-driver-state.txt') then
  begin
    if not DriverCommand('remove', TempDirectory, TempDirectory + '\srv-driver-state.txt', Code) then
      MsgBox('Native driver rollback could not start. Manual recovery is required.', mbError, MB_OK)
    else if (Code <> 0) and (Code <> 3010) then
      MsgBox('Native driver rollback did not complete. Review the SetupAPI log and remove only the SRV device and package.', mbError, MB_OK)
    else if Code = 3010 then
      MsgBox('Native driver rollback requires a Windows restart.', mbInformation, MB_OK);
  end;
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  Code: Integer;
  Directory: String;
begin
  if CurUninstallStep = usUninstall then
  begin
    Directory := ExpandConstant('{app}\driver');
    if not DriverCommand('remove', Directory, Directory + '\srv-driver-state.txt', Code) then
    begin
      MsgBox('Could not start native driver removal. Application files have not been removed.', mbError, MB_OK);
      Abort;
    end;
    if (Code <> 0) and (Code <> 3010) then
    begin
      MsgBox('Driver removal did not complete. Exit SameRoomVoice in every session, select a physical Windows microphone if needed, and retry. The installer files and journal have been retained.', mbError, MB_OK);
      Abort;
    end;
    RemoveNeedsRestart := Code = 3010;
  end;
end;

function UninstallNeedRestart: Boolean;
begin
  Result := RemoveNeedsRestart;
end;

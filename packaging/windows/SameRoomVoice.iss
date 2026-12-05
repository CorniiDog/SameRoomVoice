#ifndef AppVersion
  #error AppVersion is required
#endif
#ifndef PayloadDir
  #error PayloadDir must point to the validated native application and driver payload
#endif
#ifndef OutputPath
  #error OutputPath is required
#endif

#ifdef LifecycleFixture
  #define ProductId "SameRoomVoice.CI.Fixture"
  #define ProductName "SameRoomVoice CI Fixture"
  #define RunName "SameRoomVoice.CI.Fixture"
#else
  #define ProductId "SameRoomVoice.Native"
  #define ProductName "SameRoomVoice"
  #define RunName "SameRoomVoice"
#endif

[Setup]
AppId={#ProductId}
AppName={#ProductName}
AppVersion={#AppVersion}
AppPublisher=SameRoomVoice
DefaultDirName={autopf}\{#ProductName}
DisableDirPage=yes
DefaultGroupName={#ProductName}
DisableProgramGroupPage=yes
OutputDir={#OutputPath}
OutputBaseFilename=SameRoomVoice-Setup-{#AppVersion}-x64
ArchitecturesAllowed=x64os
ArchitecturesInstallIn64BitMode=x64os
#ifdef LifecycleFixture
MinVersion=10.0.17763
#else
MinVersion=10.0.22000
#endif
PrivilegesRequired=admin
UninstallDisplayIcon={app}\SameRoomVoice.exe
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
CloseApplications=no
RestartApplications=no
SetupMutex={#ProductId}.Setup
Uninstallable=yes
#ifdef DevelopmentBuild
SignTool=srvtest
SignedUninstaller=yes
#endif

[Tasks]
Name: "autostart"; Description: "Start SameRoomVoice automatically when signing in to Windows (all users)"; GroupDescription: "Startup:";

[Files]
Source: "{#PayloadDir}\app\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#PayloadDir}\driver\SameRoomVoiceAudio.inf"; DestDir: "{app}\driver"; Flags: ignoreversion
Source: "{#PayloadDir}\driver\SameRoomVoiceAudio.sys"; DestDir: "{app}\driver"; Flags: ignoreversion
Source: "{#PayloadDir}\driver\SameRoomVoiceAudio.cat"; DestDir: "{app}\driver"; Flags: ignoreversion
Source: "{#PayloadDir}\srv_driver_setup.exe"; DestDir: "{app}\driver"; Flags: ignoreversion
Source: "{tmp}\srv-driver-state.txt"; DestDir: "{app}\driver"; ExternalSize: 64; Flags: external ignoreversion; Check: IsFreshInstall

[Registry]
Root: HKLM64; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "{#RunName}"; ValueData: """{app}\SameRoomVoice.exe"" --startup"; Tasks: autostart; Flags: uninsdeletevalue

[Icons]
Name: "{group}\SameRoomVoice"; Filename: "{app}\SameRoomVoice.exe"
Name: "{group}\Uninstall SameRoomVoice"; Filename: "{uninstallexe}"

[Code]
var
  DriverInstalled: Boolean;
  InstallFinished: Boolean;
  DriverNeedsRestart: Boolean;
  RemoveNeedsRestart: Boolean;
  ExistingInstall: Boolean;

function IsFreshInstall: Boolean;
begin
  Result := not ExistingInstall;
end;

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

function EqualFile(const A, B: String): Boolean;
begin
  Result := FileExists(A) and FileExists(B);
  if Result then
    Result := GetSHA256OfFile(A) = GetSHA256OfFile(B);
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  Code: Integer;
  TempDirectory, InstalledDriver, PriorVersion, StartupValue: String;
  OldVersion, NewVersion: Int64;
begin
  Result := '';
  if DriverInstalled then
    Exit;
  if CompareText(ExpandConstant('{app}'), ExpandConstant('{autopf}\{#ProductName}')) <> 0 then
  begin
    Result := 'Native installation requires its protected default Program Files directory.';
    Exit;
  end;

  ExistingInstall := RegKeyExists(HKLM64, 'Software\Microsoft\Windows\CurrentVersion\Uninstall\{#ProductId}_is1');
  if RegQueryStringValue(HKLM64, 'Software\Microsoft\Windows\CurrentVersion\Run', '{#RunName}', StartupValue) then
  begin
    if not ExistingInstall or
       (CompareText(StartupValue, '"' + ExpandConstant('{app}\SameRoomVoice.exe') + '" --startup') <> 0) then
    begin
      Result := 'An unexpected startup registration exists. Remove the old prototype or recover the installation first.';
      Exit;
    end;
  end;
  if ExistingInstall then
  begin
    if not RegQueryStringValue(HKLM64, 'Software\Microsoft\Windows\CurrentVersion\Uninstall\{#ProductId}_is1', 'DisplayVersion', PriorVersion) or
       not StrToVersion(PriorVersion, OldVersion) or not StrToVersion('{#AppVersion}', NewVersion) then
    begin
      Result := 'Could not verify the installed application version.';
      Exit;
    end;
    if ComparePackedVersion(NewVersion, OldVersion) < 0 then
    begin
      Result := 'Downgrades require uninstalling the newer version first.';
      Exit;
    end;
  end
  else if FileExists(ExpandConstant('{app}\SameRoomVoice.exe')) or
          FileExists(ExpandConstant('{app}\driver\srv-driver-state.txt')) then
  begin
    Result := 'An unregistered installation was found. Recover it before continuing.';
    Exit;
  end;

  TempDirectory := ExpandConstant('{tmp}');
  ExtractTemporaryFile('srv_driver_setup.exe');
  ExtractTemporaryFile('SameRoomVoiceAudio.inf');
  ExtractTemporaryFile('SameRoomVoiceAudio.sys');
  ExtractTemporaryFile('SameRoomVoiceAudio.cat');
#ifdef DevelopmentBuild
  if not Exec(TempDirectory + '\srv_driver_setup.exe', 'check-test-mode',
      TempDirectory, SW_HIDE, ewWaitUntilTerminated, Code) or (Code <> 0) then
  begin
    Result := 'Development package requires an isolated Windows test-signing VM. Setup does not change Windows security settings.';
    Exit;
  end;
#endif

  if ExistingInstall then
  begin
    InstalledDriver := ExpandConstant('{app}\driver');
    if not EqualFile(TempDirectory + '\SameRoomVoiceAudio.inf', InstalledDriver + '\SameRoomVoiceAudio.inf') or
       not EqualFile(TempDirectory + '\SameRoomVoiceAudio.sys', InstalledDriver + '\SameRoomVoiceAudio.sys') or
       not EqualFile(TempDirectory + '\SameRoomVoiceAudio.cat', InstalledDriver + '\SameRoomVoiceAudio.cat') or
       not FileExists(InstalledDriver + '\srv-driver-state.txt') then
    begin
      Result := 'This setup changes the driver package or the installed package is incomplete. Use the previous uninstaller and then install this version. In-place driver replacement is not yet supported.';
      Exit;
    end;
    if not DriverCommand('repair', TempDirectory, InstalledDriver + '\srv-driver-state.txt', Code) then
    begin
      Result := 'Could not start native driver repair.';
      Exit;
    end;
    if (Code <> 0) and (Code <> 3010) then
    begin
      Result := 'Native driver repair failed. Close SameRoomVoice in all sessions and check SetupAPI logs.';
      Exit;
    end;
    DriverInstalled := True;
    DriverNeedsRestart := Code = 3010;
    Exit;
  end;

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
  begin
    InstallFinished := True;
    if not WizardIsTaskSelected('autostart') then
      RegDeleteValue(HKLM64, 'Software\Microsoft\Windows\CurrentVersion\Run', '{#RunName}');
  end;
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
    if not Exec(ExpandConstant('{app}\SameRoomVoice.exe'), '--restore-defaults',
        ExpandConstant('{app}'), SW_HIDE, ewWaitUntilTerminated, Code) or (Code <> 0) then
    begin
      MsgBox('Could not restore recording defaults for this account. Exit SameRoomVoice and select a physical microphone in Windows Sound settings, then retry.', mbError, MB_OK);
      Abort;
    end;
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

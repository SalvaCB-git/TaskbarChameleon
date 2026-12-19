; Built by "build.bat package", which passes Version. Needs Inno Setup 6.
#define App "TaskbarChameleon"
#define Run "Software\Microsoft\Windows\CurrentVersion\Run"
#define Approved "Software\Microsoft\Windows\CurrentVersion\Explorer\StartupApproved\Run"

[Setup]
AppId={#App}
AppName={#App}
AppVersion={#Version}
AppPublisher=SalvaCB-git
AppPublisherURL=https://github.com/SalvaCB-git/{#App}
VersionInfoVersion={#Version}
DefaultDirName={autopf}\{#App}
PrivilegesRequired=lowest
ArchitecturesAllowed=x64os
ArchitecturesInstallIn64BitMode=x64os
MinVersion=10.0.22621
DisableProgramGroupPage=yes
DisableReadyPage=yes
LicenseFile=..\LICENSE
SetupIconFile=..\src\app.ico
UninstallDisplayIcon={app}\{#App}.exe
WizardStyle=modern
SolidCompression=yes
OutputDir=..\dist
OutputBaseFilename={#App}-{#Version}-setup
; Explorer has our DLL open: without this, Setup would offer to close Explorer. --exit closes the app instead.
CloseApplications=no

[Languages]
Name: en; MessagesFile: compiler:Default.isl
Name: es; MessagesFile: compiler:Languages\Spanish.isl

[CustomMessages]
en.StillRunning=TaskbarChameleon could not be closed. Close it from its icon and try again.
es.StillRunning=No se ha podido cerrar TaskbarChameleon. Ciérralo desde su icono y vuelve a intentarlo.
en.OldDll=The update is installed. Explorer keeps using the previous taskbar component until you next sign in to Windows.
es.OldDll=La actualización está instalada. El Explorador seguirá usando el componente anterior de la barra hasta que vuelvas a iniciar sesión en Windows.

[Files]
Source: ..\bin\{#App}.exe; DestDir: {app}; Flags: ignoreversion
Source: ..\bin\{#App}.Settings.exe; DestDir: {app}; Flags: ignoreversion
Source: ..\bin\{#App}.Tap-{#Version}.dll; DestDir: {app}; Flags: ignoreversion
Source: ..\LICENSE; DestDir: {app}; Flags: ignoreversion

[Icons]
Name: {autoprograms}\{#App}; Filename: {app}\{#App}.exe

[Registry]
; An update keeps the choice the user made in the settings window.
Root: HKCU; Subkey: {#Run}; ValueType: string; ValueName: {#App}; ValueData: """{app}\{#App}.exe"""; Check: FirstInstall
Root: HKCU; Subkey: {#Run}; ValueType: none; ValueName: {#App}; Flags: dontcreatekey uninsdeletevalue
Root: HKCU; Subkey: {#Approved}; ValueType: none; ValueName: {#App}; Flags: dontcreatekey uninsdeletevalue
Root: HKCU; Subkey: Software\{#App}; Flags: dontcreatekey uninsdeletekey

[Run]
Filename: {app}\{#App}.exe; Flags: nowait

[UninstallRun]
; Closes the app and gives the theme back, even if the app had died before.
Filename: {app}\{#App}.exe; Parameters: --exit; RunOnceId: Exit

[Code]
var
  OldTap: Boolean;

function FirstInstall: Boolean;
begin
  Result := not RegKeyExists(HKCU, 'Software\Microsoft\Windows\CurrentVersion\Uninstall\{#App}_is1');
end;

// Explorer holds the DLL until it restarts. A DLL in use cannot be deleted, but it can be moved away.
procedure RetireDlls;
var
  Found: TFindRec;
  Path: String;
begin
  if FindFirst(ExpandConstant('{app}\{#App}.Tap-*.dll'), Found) then
  try
    repeat
      Path := ExpandConstant('{app}\') + Found.Name;
      if not DeleteFile(Path) then
        RenameFile(Path, GenerateUniqueName(GetTempDir, '.old'));
    until not FindNext(Found);
  finally
    FindClose(Found);
  end;
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  Code: Integer;
begin
  if FileExists(ExpandConstant('{app}\{#App}.exe')) then
    if not Exec(ExpandConstant('{app}\{#App}.exe'), '--exit', '', SW_HIDE, ewWaitUntilTerminated, Code) or (Code <> 0) then
    begin
      Result := CustomMessage('StillRunning');
      Exit;
    end;
  OldTap := CheckForMutexes('Local\{#App}.Tap');
  RetireDlls;
end;

procedure CurPageChanged(CurPageID: Integer);
begin
  if (CurPageID = wpFinished) and OldTap then
    WizardForm.FinishedLabel.Caption := CustomMessage('OldDll');
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep = usUninstall then
    RetireDlls;
end;

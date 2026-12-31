; The installer of TidalPCARGB. Needs Inno Setup 6.1 or later.
; Run BuildAndPackage.ps1 instead of compiling this file directly: it builds and tests TidalPCARGB first,
; and gives AppSourceDir (the folder with TidalPCARGB.Client and TidalPCARGB.Service) and MyAppVersion.

#define MyAppName "TidalPCARGB"
#define MyAppPublisher "RevSphereDev"
#define MyAppExeName "TidalPCARGB.exe"
#define MyServiceExeName "TidalPCARGB.Service.exe"
#define MyScreenExeName "TidalPCARGB.Screen.exe"

#ifndef AppSourceDir
  #define AppSourceDir "..\build\Installer\app"
#endif
#ifndef MyAppVersion
  #error Run BuildAndPackage.ps1
#endif

[Setup]
; Identifies TidalPCARGB on every PC, so that a new version replaces the old one. Never change it.
AppId={{DDE2DBBE-A925-4812-9E57-C421ED466E8B}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppVerName={#MyAppName} {#MyAppVersion}
AppPublisher={#MyAppPublisher}
VersionInfoVersion={#MyAppVersion}
; The folder cannot be chosen: the service has high rights, so it must lie where normal programs cannot change it.
DefaultDirName={autopf}\{#MyAppPublisher}\{#MyAppName}
DisableDirPage=yes
DefaultGroupName={#MyAppName}
DisableProgramGroupPage=yes
OutputDir=Output
OutputBaseFilename={#MyAppName}-Setup-{#MyAppVersion}
SetupIconFile=..\src\TidalPCARGB.Client\Assets\TidalPCARGB.ico
UninstallDisplayIcon={app}\TidalPCARGB.Client\{#MyAppExeName}
Compression=lzma
SolidCompression=yes
WizardStyle=modern
ArchitecturesAllowed=x64
ArchitecturesInstallIn64BitMode=x64
MinVersion=10.0.19041
PrivilegesRequired=admin
; PrepareToInstall closes the app and the service.
CloseApplications=no

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"

[InstallDelete]
; So that device files and effects that are gone in a new version do not stay. The user's own effects are elsewhere.
Type: files; Name: "{app}\TidalPCARGB.Service\devices\*.json"
Type: filesandordirs; Name: "{app}\TidalPCARGB.Service\effects"

[Files]
; Everything except what only a developer needs.
Source: "{#AppSourceDir}\*"; DestDir: "{app}"; Excludes: "*.pdb,*.lib,*.exp"; \
    Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{group}\{#MyAppName}"; Filename: "{app}\TidalPCARGB.Client\{#MyAppExeName}"
Name: "{autodesktop}\{#MyAppName}"; Filename: "{app}\TidalPCARGB.Client\{#MyAppExeName}"; Tasks: desktopicon

[Run]
Filename: "{app}\TidalPCARGB.Client\{#MyAppExeName}"; Description: "{cm:LaunchProgram,{#MyAppName}}"; Flags: nowait postinstall skipifsilent

[Code]
// Runs a program without a window. True when it reports success.
function RunHidden(const FileName, Parameters: String): Boolean;
var
  ResultCode: Integer;
begin
  Result := Exec(FileName, Parameters, '', SW_HIDE, ewWaitUntilTerminated, ResultCode) and (ResultCode = 0);
end;

// Closes the app, and the service when it runs as a normal program. Neither has anything to save.
procedure ClosePrograms;
begin
  RunHidden(ExpandConstant('{sys}\taskkill.exe'), '/f /im {#MyAppExeName}');
  RunHidden(ExpandConstant('{sys}\taskkill.exe'), '/f /im {#MyServiceExeName}');
  RunHidden(ExpandConstant('{sys}\taskkill.exe'), '/f /im {#MyScreenExeName}');
  Sleep(500); // Until Windows has released the files.
end;

// Stops and removes the Windows service, wherever it was installed. True when there is none left.
function RemoveService: Boolean;
var
  Command: String;
begin
  Result := True;
  if not RegQueryStringValue(HKLM, 'SYSTEM\CurrentControlSet\Services\{#MyAppName}', 'ImagePath', Command) then
    Exit;
  Command := RemoveQuotes(Command);
  if FileExists(Command) then
    Result := RunHidden(Command, '--uninstall')
  else
    Result := RunHidden(ExpandConstant('{sys}\sc.exe'), 'delete {#MyAppName}'); // Somebody deleted the program.
end;

// Asks before an update, and stops when this version or a newer one is already installed.
function InitializeSetup(): Boolean;
var
  OldText: String;
  OldVersion, NewVersion: Int64;
begin
  Result := True;
  if not RegQueryStringValue(HKA, 'Software\Microsoft\Windows\CurrentVersion\Uninstall\' +
     ExpandConstant('{#SetupSetting("AppId")}') + '_is1', 'DisplayVersion', OldText) then
    Exit;
  if not StrToVersion(OldText, OldVersion) or not StrToVersion('{#MyAppVersion}', NewVersion) then
    Exit;

  if ComparePackedVersion(OldVersion, NewVersion) < 0 then
    Result := SuppressibleMsgBox('Version ' + OldText + ' of {#MyAppName} is already installed. Do you want to update?',
      mbConfirmation, MB_YESNO, IDYES) = IDYES
  else
  begin
    SuppressibleMsgBox('Version ' + OldText + ' of {#MyAppName} is already installed. This installer will exit.',
      mbInformation, MB_OK, IDOK);
    Result := False;
  end;
end;

// Files of a running program cannot be replaced.
function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  if RemoveService then
    ClosePrograms
  else
    Result := 'The old lighting service could not be removed. Restart Windows and try again.';
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if (CurStep = ssPostInstall) and
     not RunHidden(ExpandConstant('{app}\TidalPCARGB.Service\{#MyServiceExeName}'), '--install') then
    SuppressibleMsgBox('The lighting service could not be installed or started, so the lights will not work.' + #13#10 +
      'Restart Windows. If that does not help, uninstall {#MyAppName} and install it again.', mbError, MB_OK, IDOK);
end;

// The service writes its settings and its log to its own folder, so they are not part of the installed files.
procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  Data: String;
begin
  if CurUninstallStep = usUninstall then
  begin
    if not RemoveService then
    begin
      SuppressibleMsgBox('The lighting service could not be removed. Restart Windows and try again.', mbError, MB_OK, IDOK);
      Abort;
    end;
    ClosePrograms;
  end;

  Data := ExpandConstant('{commonappdata}\{#MyAppName}');
  if (CurUninstallStep = usPostUninstall) and DirExists(Data) and
     (SuppressibleMsgBox('Do you also want to delete your light settings?', mbConfirmation, MB_YESNO or MB_DEFBUTTON2, IDNO) = IDYES) then
    DelTree(Data, True, True, True);
end;

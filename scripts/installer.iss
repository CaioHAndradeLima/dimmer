; Inno Setup script: builds dimmer-setup.exe. Run by CI (.github/workflows/build.yml):
;   iscc /DAppVersion=0.8 /DExe=<path to dimmer.exe> /DPdb=<path to dimmer.pdb> /O<output dir> scripts\installer.iss
; Installs for the current user only, so it needs no administrator rights.

[Setup]
; never change AppId: it is how a new version finds and replaces the old one
AppId={{6B0E2B0C-6A0B-4B53-9E0D-3B7C0E6C9F41}
AppName=dimmer
AppVersion={#AppVersion}
AppPublisher=CaioHAndradeLima
AppPublisherURL=https://github.com/CaioHAndradeLima/dimmer
DefaultDirName={localappdata}\Programs\dimmer
PrivilegesRequired=lowest
; 64-bit build
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
DisableProgramGroupPage=yes
DisableDirPage=yes
DisableReadyPage=yes
CloseApplications=no
OutputBaseFilename=dimmer-setup
SetupIconFile=..\src\dimmer.ico
UninstallDisplayIcon={app}\dimmer.exe
WizardStyle=modern

[Tasks]
Name: startup; Description: "Start dimmer when I sign in to Windows"; Flags: unchecked

[Files]
Source: "{#Exe}"; DestDir: "{app}"; DestName: "dimmer.exe"; Flags: ignoreversion
; debug symbols: lets a crash log name the function that failed
Source: "{#Pdb}"; DestDir: "{app}"; DestName: "dimmer.pdb"; Flags: ignoreversion
Source: "..\LICENSE.txt"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{userprograms}\dimmer"; Filename: "{app}\dimmer.exe"

[Registry]
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "dimmer"; ValueData: """{app}\dimmer.exe"""; Tasks: startup; Flags: uninsdeletevalue
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: none; ValueName: "dimmer"; Tasks: not startup; Flags: deletevalue

[Run]
Filename: "{app}\dimmer.exe"; Description: "Start dimmer now"; Flags: nowait postinstall

[UninstallRun]
Filename: "{sys}\taskkill.exe"; Parameters: "/F /IM dimmer.exe"; Flags: runhidden; RunOnceId: "StopDimmer"

[Code]
{ dimmer saves every change right away, so stopping it loses nothing. this also
  stops a copy that was started from another folder; two would dim twice. }
function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  Code: Integer;
begin
  Exec(ExpandConstant('{sys}\taskkill.exe'), '/F /IM dimmer.exe', '', SW_HIDE, ewWaitUntilTerminated, Code);
  Sleep(500);
  Result := '';
end;

; Inno Setup script for LibreIR (CI: iscc /DAppVersion=x.y.z packaging\windows\libreir.iss)
; Installs the deployed folder dist\LibreIR (program, command line, Qt) per user by default.
#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif

[Setup]
; until 0.10.0 the id was the one LibreSorb has, too: Windows took the two for one program (see [Code])
AppId={{35920794-6094-4042-988F-B7DEBA66D622}
AppName=LibreIR
AppVersion={#AppVersion}
AppPublisher=LibreIR contributors
AppPublisherURL=https://github.com/ohlincha/libreir
DefaultDirName={autopf}\LibreIR
DefaultGroupName=LibreIR
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.17763
OutputDir=..\..\dist
OutputBaseFilename=LibreIR-{#AppVersion}-Windows-x64-Setup
SetupIconFile=..\..\resources\icon.ico
UninstallDisplayIcon={app}\LibreIR.exe
LicenseFile=..\..\LICENSE
Compression=lzma2
SolidCompression=yes
WizardStyle=modern

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"

[Files]
Source: "..\..\dist\LibreIR\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{group}\LibreIR"; Filename: "{app}\LibreIR.exe"
Name: "{group}\LibreIR (simulator, no instrument)"; Filename: "{app}\LibreIR.exe"; Parameters: "--demo"
Name: "{autodesktop}\LibreIR"; Filename: "{app}\LibreIR.exe"; Tasks: desktopicon

[Code]
const OldKey = 'Software\Microsoft\Windows\CurrentVersion\Uninstall\{8C8697B8-1737-435A-B253-AE5C7D444342}_is1';

// LibreIR up to 0.10.0 under its old id is removed first, else it stays in the list of programs. Only when it is in a folder
// of its own: where LibreSorb was installed on top of it (or the other way round) nothing is touched.
function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  Name, Dir, Uninst: String;
  Code: Integer;
begin
  Result := '';
  if not RegQueryStringValue(HKA, OldKey, 'DisplayName', Name) then exit;
  if Pos('LibreIR', Name) <> 1 then exit;
  if not RegQueryStringValue(HKA, OldKey, 'InstallLocation', Dir) then exit;
  if not RegQueryStringValue(HKA, OldKey, 'UninstallString', Uninst) then exit;
  Dir := RemoveBackslashUnlessRoot(Dir);
  if CompareText(ExtractFileName(Dir), 'LibreIR') <> 0 then exit;
  if FileExists(Dir + '\LibreSorb.exe') then exit;
  Exec(RemoveQuotes(Uninst), '/VERYSILENT /SUPPRESSMSGBOXES /NORESTART', '', SW_HIDE, ewWaitUntilTerminated, Code);
end;

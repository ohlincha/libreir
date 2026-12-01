; Inno Setup script for LibreIR (CI: iscc /DAppVersion=x.y.z packaging\windows\libreir.iss)
; Installs the deployed folder dist\LibreIR (program, command line, Qt) per user by default.
#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif

[Setup]
AppId={{AF7D83C0-5737-422C-AFCE-B7ED2539E0E7}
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
Name: "{group}\LibreIR (simulated Shimadzu UV-2101PC)"; Filename: "{app}\LibreIR.exe"; Parameters: "--demo uv2101pc"
Name: "{autodesktop}\LibreIR"; Filename: "{app}\LibreIR.exe"; Tasks: desktopicon

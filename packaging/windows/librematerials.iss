; Inno Setup script for LibreMaterials (CI: iscc /DAppVersion=x.y.z packaging\windows\librematerials.iss)
; Installs the deployed folder dist\LibreMaterials (LibreMaterials, Qt) per user by default.
#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif
#define MinWin "10.0.17763"
#define OutName "LibreMaterials-" + AppVersion + "-Windows-x64-Setup"

[Setup]
AppId={{13825A5B-2360-4D81-9168-8A1BC906DCD6}
AppName=LibreMaterials
AppVersion={#AppVersion}
AppPublisher=C. André Ohlin, Umeå University
AppPublisherURL=https://github.com/ohlincha/librematerials
DefaultDirName={autopf}\LibreMaterials
DefaultGroupName=LibreMaterials
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion={#MinWin}
OutputDir=..\..\dist
OutputBaseFilename={#OutName}
SetupIconFile=..\..\resources\icon.ico
UninstallDisplayIcon={app}\LibreMaterials.exe
LicenseFile=..\..\LICENSE
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
ChangesAssociations=yes

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"

[Files]
Source: "..\..\resources\sample.ico"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\..\dist\LibreMaterials\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

; double-click a sample someone sent, or a project
[Registry]
Root: HKA; Subkey: "Software\Classes\.lmsample\OpenWithProgids"; ValueType: string; ValueName: "LibreMaterials.sample"; ValueData: ""; Flags: uninsdeletevalue
Root: HKA; Subkey: "Software\Classes\.lmproj\OpenWithProgids"; ValueType: string; ValueName: "LibreMaterials.sample"; ValueData: ""; Flags: uninsdeletevalue
Root: HKA; Subkey: "Software\Classes\.lmsample"; ValueType: string; ValueName: ""; ValueData: "LibreMaterials.sample"; Flags: uninsdeletevalue
Root: HKA; Subkey: "Software\Classes\.lmproj"; ValueType: string; ValueName: ""; ValueData: "LibreMaterials.sample"; Flags: uninsdeletevalue
Root: HKA; Subkey: "Software\Classes\LibreMaterials.sample"; ValueType: string; ValueName: ""; ValueData: "LibreMaterials sample"; Flags: uninsdeletekey
Root: HKA; Subkey: "Software\Classes\LibreMaterials.sample\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\sample.ico"
Root: HKA; Subkey: "Software\Classes\LibreMaterials.sample\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\LibreMaterials.exe"" ""%1"""

[Icons]
Name: "{group}\LibreMaterials"; Filename: "{app}\LibreMaterials.exe"
Name: "{autodesktop}\LibreMaterials"; Filename: "{app}\LibreMaterials.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\LibreMaterials.exe"; Description: "Start LibreMaterials"; Flags: nowait postinstall skipifsilent

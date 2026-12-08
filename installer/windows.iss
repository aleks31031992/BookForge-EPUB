#define AppName "BookForge EPUB"
#define AppVersion "0.1.0"
#define AppExeName "BookForgeEPUB.exe"

[Setup]
AppId={{2F97C2D6-5B0A-4E4C-8E8C-5D00F45D6CB8}
AppName={#AppName}
AppVersion={#AppVersion}
AppPublisher=BookForge contributors
DefaultDirName={autopf}\\BookForge EPUB
DefaultGroupName={#AppName}
ArchitecturesAllowed=x64
ArchitecturesInstallIn64BitMode=x64
LicenseFile=..\\LICENSE
OutputDir=..\\artifacts
OutputBaseFilename=BookForge-EPUB-Setup-x64
Compression=lzma
SolidCompression=yes
WizardStyle=modern
UninstallDisplayIcon={app}\\{#AppExeName}
ChangesAssociations=yes

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "Create a &desktop shortcut"; GroupDescription: "Additional icons:"; Flags: unchecked

[Files]
Source: "..\\dist\\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{autoprograms}\\{#AppName}"; Filename: "{app}\\{#AppExeName}"
Name: "{autodesktop}\\{#AppName}"; Filename: "{app}\\{#AppExeName}"; Tasks: desktopicon

[Registry]
; Advertise the file type in Windows and wire double-click/open to the installed app.
Root: HKCR; Subkey: ".epub"; ValueType: string; ValueName: ""; ValueData: "BookForgeEPUB"; Flags: uninsdeletevalue
Root: HKCR; Subkey: "BookForgeEPUB"; ValueType: string; ValueName: ""; ValueData: "EPUB book"; Flags: uninsdeletekey
Root: HKCR; Subkey: "BookForgeEPUB\\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\\{#AppExeName},0"
Root: HKCR; Subkey: "BookForgeEPUB\\shell\\open\\command"; ValueType: string; ValueName: ""; ValueData: """{app}\\{#AppExeName}"" ""%1"""

[Run]
Filename: "{app}\\{#AppExeName}"; Description: "Launch {#AppName}"; Flags: nowait postinstall skipifsilent

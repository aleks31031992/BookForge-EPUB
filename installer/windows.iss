#define AppName "BookForge EPUB"
#define AppVersion "0.4.0"

[Setup]
AppId={{2F97C2D6-5B0A-4E4C-8E8C-5D00F45D6CB8}
AppName={#AppName}
AppVersion={#AppVersion}
AppPublisher=BookForge contributors
DefaultDirName={autopf}\BookForge EPUB
DefaultGroupName={#AppName}
ArchitecturesAllowed=x64
ArchitecturesInstallIn64BitMode=x64
LicenseFile=..\LICENSE
OutputDir=..\artifacts
OutputBaseFilename=BookForge-EPUB-{#AppVersion}-Setup-x64
Compression=lzma
SolidCompression=yes
WizardStyle=modern
SetupIconFile=..\build\bookforge.ico
UninstallDisplayIcon={app}\BookForgeEPUB.exe

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "Create a &desktop shortcut"; GroupDescription: "Additional icons:"; Flags: unchecked

[Files]
Source: "..\dist\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{autoprograms}\{#AppName}"; Filename: "{app}\BookForgeEPUB.exe"
Name: "{autodesktop}\{#AppName}"; Filename: "{app}\BookForgeEPUB.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\BookForgeEPUB.exe"; Description: "Launch {#AppName}"; Flags: nowait postinstall skipifsilent

; The Windows installer (docs/phase20-ready-for-real-use.md), built with Inno Setup 6:
; First: installer\bundle-python.ps1, which makes installer\python. Then:
;   iscc /DAppVersion=0.1.0 /DSourceDir=<the app's build folder> installer\LiveDAW.iss
; SourceDir is the folder holding "Live DAW.exe" (build\src\LiveDAW_artefacts\Release), with the
; plugin host, sidecars, songs and mappings the build copies next to it.

#ifndef AppVersion
  #define AppVersion "0.1.0"
#endif
#ifndef SourceDir
  #define SourceDir "..\build\src\LiveDAW_artefacts\Release"
#endif

#ifndef PythonDir
  #define PythonDir "python"
#endif

[Setup]
AppId={{6B2E6A3E-6C1F-4F0B-9E3A-4C1D2B7A5E10}
AppName=Live DAW
AppVersion={#AppVersion}
AppPublisher=Live DAW
DefaultDirName={autopf}\Live DAW
DefaultGroupName=Live DAW
DisableProgramGroupPage=yes
LicenseFile=LICENCE-NOTE.txt
OutputDir=Output
OutputBaseFilename=Live DAW Setup {#AppVersion}
Compression=lzma2
SolidCompression=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
WizardStyle=modern
UninstallDisplayIcon={app}\Live DAW.exe
; Settings, logs, recordings and songs in Documents are the musician's: the uninstaller leaves them.

[Tasks]
Name: "desktopicon"; Description: "Create a &desktop shortcut"; GroupDescription: "Shortcuts:"

[Files]
Source: "{#SourceDir}\Live DAW.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#SourceDir}\LiveDAWPluginHost.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#SourceDir}\*"; DestDir: "{app}"; Excludes: "*.exe,*.pdb,*.ilk,__pycache__,*.pyc,.venv,.pytest_cache"; Flags: ignoreversion recursesubdirs createallsubdirs
; Python with everything the helpers need (bundle-python.ps1), so there's nothing else to install.
Source: "{#PythonDir}\*"; DestDir: "{app}\python"; Flags: ignoreversion recursesubdirs createallsubdirs

[InstallDelete]
; An older version's Python, so its packages never mix with the new ones.
Type: filesandordirs; Name: "{app}\python"

[UninstallDelete]
Type: filesandordirs; Name: "{app}\python"

[Icons]
Name: "{group}\Live DAW"; Filename: "{app}\Live DAW.exe"
Name: "{group}\Uninstall Live DAW"; Filename: "{uninstallexe}"
Name: "{autodesktop}\Live DAW"; Filename: "{app}\Live DAW.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\Live DAW.exe"; Description: "Start Live DAW"; Flags: postinstall nowait skipifsilent

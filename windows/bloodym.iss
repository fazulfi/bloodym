#ifndef AppVersion
#define AppVersion "0.0.0"
#endif

[Setup]
AppId={{8D3F6E1B-4C2A-4B7E-9A51-6B0F2D7C9E34}
AppName=Bloodym
AppVersion={#AppVersion}
AppPublisher=Bloodym
AppPublisherURL=https://github.com/gusquadri/bloodym
AppSupportURL=https://github.com/gusquadri/bloodym/issues
AppUpdatesURL=https://github.com/gusquadri/bloodym/releases/latest
DefaultDirName={localappdata}\Programs\Bloodym
DefaultGroupName=Bloodym
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputDir=..\out
OutputBaseFilename=Bloodym-setup-win64
SetupIconFile=bloodym.ico
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
UninstallDisplayIcon={app}\bloodym-gui.exe
DisableReadyPage=yes
CloseApplications=yes

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "Create a desktop shortcut"; GroupDescription: "Additional shortcuts:"; Flags: unchecked
Name: "startmenu"; Description: "Add Bloodym to the Start menu"; GroupDescription: "Additional shortcuts:"

[Files]
Source: "..\out\win64\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{group}\Bloodym"; Filename: "{app}\bloodym-gui.exe"; Tasks: startmenu
Name: "{group}\Bloodym (terminal)"; Filename: "{app}\bloodym.exe"; Tasks: startmenu
Name: "{group}\Uninstall Bloodym"; Filename: "{uninstallexe}"; Tasks: startmenu
Name: "{autodesktop}\Bloodym"; Filename: "{app}\bloodym-gui.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\bloodym-gui.exe"; Description: "Launch Bloodym"; Flags: nowait postinstall skipifsilent

[UninstallDelete]
Type: filesandordirs; Name: "{app}\assets"
Type: filesandordirs; Name: "{localappdata}\Bloodym\cache"

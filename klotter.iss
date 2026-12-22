; Installeras per användare, utan admin. Mappen måste vara skrivbar: klotter.ini ligger bredvid exe-filen.
#define Ver GetVersionNumbersString("klotter.exe")
[Setup]
AppId={{6E0B8E52-3C1D-4B57-9A6F-2D5C7F41B8A3}
AppName=Klotter
AppVersion={#Ver}
AppVerName=Klotter
AppPublisher=Klotter
VersionInfoVersion={#Ver}
DefaultDirName={localappdata}\Programs\Klotter
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
MinVersion=10.0
AppMutex=Local\KlotterInstans
SetupIconFile=klotter.ico
UninstallDisplayIcon={app}\klotter.exe
OutputDir=dist
OutputBaseFilename=Klotter-Setup
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
ShowLanguageDialog=yes
LanguageDetectionMethod=none
[Languages]
Name: "en"; MessagesFile: "compiler:Default.isl"
Name: "sv"; MessagesFile: "compiler:Languages\Swedish.isl"
[CustomMessages]
en.Tip=Draw on your screen
sv.Tip=Rita på skärmen
[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; Flags: unchecked
[Files]
Source: "klotter.exe"; DestDir: "{app}"; Flags: ignoreversion
; UTF-16 med BOM, annars tappar ini-API:t åäö i sökvägar.
Source: "standard.ini"; DestDir: "{app}"; DestName: "klotter.ini"; Flags: onlyifdoesntexist
[INI]
Filename: "{app}\klotter.ini"; Section: "klotter"; Key: "svenska"; String: "0"; Flags: createkeyifdoesntexist; Languages: en
Filename: "{app}\klotter.ini"; Section: "klotter"; Key: "svenska"; String: "1"; Flags: createkeyifdoesntexist; Languages: sv
[Icons]
Name: "{autoprograms}\Klotter"; Filename: "{app}\klotter.exe"; Comment: "{cm:Tip}"
Name: "{autodesktop}\Klotter"; Filename: "{app}\klotter.exe"; Tasks: desktopicon
[Registry]
; Appens egen autostart ska bort vid avinstallation.
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueName: "Klotter"; ValueType: none; Flags: uninsdeletevalue dontcreatekey
[Run]
Filename: "{app}\klotter.exe"; Description: "{cm:LaunchProgram,Klotter}"; Flags: nowait postinstall skipifsilent
[UninstallDelete]
Type: files; Name: "{app}\klotter.ini"
Type: files; Name: "{app}\klotter.ink"

; Inno Setup script for JamFoundry (Windows 10/11, 64 bit).
; Built by .github/workflows/release-windows.yml:
;   ISCC.exe /DAppVersion=0.2.0 /DSourceDir="...\dist\JamFoundry" /DOutputName=JamFoundry-v0.2.0-setup JamFoundry.iss
; SourceDir is the same folder that goes into the portable ZIP.

#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif
#ifndef SourceDir
  #define SourceDir "..\..\dist\JamFoundry"
#endif
#ifndef OutputName
  #define OutputName "JamFoundry-setup"
#endif
#define AppExe "JamFoundry.exe"
; ASIO4ALL is optional: the task only exists when the CI found the installer.
#define HaveAsio4All FileExists(SourceDir + "\Treiber\ASIO4ALL-setup.exe")

[Setup]
; Never change the AppId: updates and the uninstaller find earlier installs by it.
AppId={{394C2EE4-C0B7-4F22-9AED-CD3765B71064}
AppName=JamFoundry
AppVersion={#AppVersion}
AppVerName=JamFoundry {#AppVersion}
AppPublisher=JamFoundry
AppPublisherURL=https://github.com/nikh93/JamFoundry
VersionInfoVersion={#AppVersion}
DefaultDirName={autopf}\JamFoundry
DefaultGroupName=JamFoundry
DisableProgramGroupPage=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
; Program Files for everyone by default; the dialog also allows a per-user install without admin rights.
PrivilegesRequired=admin
PrivilegesRequiredOverridesAllowed=dialog
OutputDir=..\..\installer-out
OutputBaseFilename={#OutputName}
SetupIconFile=..\icon\app.ico
UninstallDisplayIcon={app}\{#AppExe}
UninstallDisplayName=JamFoundry
Compression=lzma2/ultra64
SolidCompression=yes
WizardStyle=modern
ChangesAssociations=yes
CloseApplications=yes
InfoBeforeFile={#SourceDir}\LIESMICH.txt

[Languages]
Name: "de"; MessagesFile: "compiler:Languages\German.isl"
Name: "en"; MessagesFile: "compiler:Default.isl"

[CustomMessages]
de.AssocTask=Projektdateien (.tonproj) mit JamFoundry öffnen
en.AssocTask=Open project files (.tonproj) with JamFoundry
de.AssocGroup=Dateizuordnung:
en.AssocGroup=File association:
de.PresetTask=Werks-Presets für Valhalla Supermassive installieren
en.PresetTask=Install the factory presets for Valhalla Supermassive
de.PluginGroup=Plugins:
en.PluginGroup=Plugins:
de.DriverGroup=Treiber:
en.DriverGroup=Drivers:
de.AsioTask=ASIO4ALL installieren (ASIO-Treiber für Interfaces ohne eigenen ASIO-Treiber)
en.AsioTask=Install ASIO4ALL (ASIO driver for interfaces without their own)
de.AsioStatus=ASIO4ALL wird installiert …
en.AsioStatus=Installing ASIO4ALL …
de.ProjectType=JamFoundry Projekt
en.ProjectType=JamFoundry project
de.ReadMe=JamFoundry – Liesmich
en.ReadMe=JamFoundry – Read me

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked
Name: "tonproj"; Description: "{cm:AssocTask}"; GroupDescription: "{cm:AssocGroup}"
Name: "presets"; Description: "{cm:PresetTask}"; GroupDescription: "{cm:PluginGroup}"
#if HaveAsio4All
; Off by default: interfaces with their own ASIO driver (Focusrite, Steinberg, RME …) do not need it.
Name: "asio4all"; Description: "{cm:AsioTask}"; GroupDescription: "{cm:DriverGroup}"; Flags: unchecked
#endif

[Files]
; The app finds its resources, FFmpeg and the bundled VST3 plugins next to the exe.
Source: "{#SourceDir}\*"; DestDir: "{app}"; Excludes: "Supermassive-Presets"; Flags: recursesubdirs createallsubdirs ignoreversion
; Supermassive looks for its factory presets here; they stay when JamFoundry is uninstalled.
Source: "{#SourceDir}\Supermassive-Presets\Factory\*"; DestDir: "{commonappdata}\Valhalla DSP, LLC\ValhallaSupermassive\Presets\Factory"; \
    Tasks: presets; Flags: recursesubdirs createallsubdirs onlyifdoesntexist uninsneveruninstall skipifsourcedoesntexist

[InstallDelete]
; The app was called "Ton of Able" up to v0.3.0. An update keeps the install folder (same AppId)
; but replaces the old exe and its shortcuts.
Type: files; Name: "{app}\Ton of Able.exe"
Type: files; Name: "{autoprograms}\Ton of Able.lnk"
Type: files; Name: "{autoprograms}\Ton of Able – Liesmich.lnk"
Type: files; Name: "{autoprograms}\Ton of Able – Read me.lnk"
Type: files; Name: "{autodesktop}\Ton of Able.lnk"

[Icons]
Name: "{autoprograms}\JamFoundry"; Filename: "{app}\{#AppExe}"
Name: "{autoprograms}\{cm:ReadMe}"; Filename: "{app}\LIESMICH.txt"
Name: "{autodesktop}\JamFoundry"; Filename: "{app}\{#AppExe}"; Tasks: desktopicon

[Registry]
Root: HKA; Subkey: "Software\Classes\.tonproj"; ValueType: string; ValueName: ""; ValueData: "JamFoundry.Project"; Flags: uninsdeletevalue; Tasks: tonproj
Root: HKA; Subkey: "Software\Classes\JamFoundry.Project"; ValueType: string; ValueName: ""; ValueData: "{cm:ProjectType}"; Flags: uninsdeletekey; Tasks: tonproj
Root: HKA; Subkey: "Software\Classes\JamFoundry.Project\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\{#AppExe},0"; Tasks: tonproj
Root: HKA; Subkey: "Software\Classes\JamFoundry.Project\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\{#AppExe}"" ""%1"""; Tasks: tonproj

[Run]
#if HaveAsio4All
; The driver installer (NSIS) runs silently; shellexec lets it ask for admin rights in a per-user install.
Filename: "{app}\Treiber\ASIO4ALL-setup.exe"; Parameters: "/S"; StatusMsg: "{cm:AsioStatus}"; Tasks: asio4all; Flags: shellexec waituntilterminated skipifdoesntexist
#endif
Filename: "{app}\{#AppExe}"; Description: "{cm:LaunchProgram,JamFoundry}"; Flags: nowait postinstall skipifsilent

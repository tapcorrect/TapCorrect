; The installer: dist\TapCorrect-Setup-<version>.exe, built by
; scripts\installer.ps1 with Inno Setup 6 from the Release build that
; scripts\package.ps1 makes (build-release\bin - static C++ runtime, so the
; other PC needs nothing else). Saved as UTF-8 with a BOM, which is how
; Inno Setup reads the German texts correctly.
;
; Installs to Program Files, registers the text service, adds the tray app
; to "Start with Windows" (a task the user can untick) and starts it.
; Updates and uninstalling never close the user's apps: the text service is
; loaded into every running app, so a file in use is renamed and deleted at
; the next restart instead (as build.ps1 does).

#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif
#ifndef SourceDir
  #define SourceDir "..\build-release\bin"
#endif
; "-diagnostics" for the diagnostics build (scripts\installer.ps1
; -Diagnostics; src/common/diagnostics.h) - the same app, same AppId, so
; either installer updates the other in place.
#ifndef Suffix
  #define Suffix ""
#endif

[Setup]
AppId={{36ABD995-0287-4300-A3EF-2D60D7EECFA9}
; Shown as "TapCorrect"; the AppId, the file names and the data folder keep
; the codename PredictiveInput, so every installed copy updates in place.
AppName=TapCorrect
AppVersion={#AppVersion}
AppPublisher=TapCorrect
VersionInfoVersion={#AppVersion}
; Always under Program Files, never a folder of the user's choice: the text
; service is loaded into every app of every user, elevated ones included, so
; its folder must be one only administrators can write to (a new folder at
; a drive root, for one, lets every signed-in user change it). An update
; stays in the folder it was installed to only if that is directly under
; Program Files (Program Files\PredictiveInput from before the rename); a
; copy anywhere else moves to Program Files\TapCorrect - see InstallDir.
DefaultDirName={code:InstallDir}
UsePreviousAppDir=no
DisableProgramGroupPage=yes
DisableDirPage=yes
; Registering a text service writes to HKEY_LOCAL_MACHINE.
PrivilegesRequired=admin
; The text service is a 64-bit DLL: it runs in 64-bit apps on x64 Windows.
ArchitecturesAllowed=x64os
ArchitecturesInstallIn64BitMode=x64os
MinVersion=10.0
OutputDir=..\dist
OutputBaseFilename=TapCorrect-Setup-{#AppVersion}{#Suffix}
SetupIconFile=..\resources\icons\PredictiveInput.ico
UninstallDisplayIcon={app}\PredictiveInputTray.exe
UninstallDisplayName=TapCorrect
WizardStyle=modern
Compression=lzma2
SolidCompression=yes
; Every running app has the text service loaded - closing them (Restart
; Manager) is not the installer's business; see MoveAside below.
CloseApplications=no
RestartApplications=no
; "Start with Windows" and the settings are per user, by design.
UsedUserAreasWarning=no

[Languages]
Name: "de"; MessagesFile: "compiler:Languages\German.isl"
Name: "en"; MessagesFile: "compiler:Default.isl"

[Messages]
de.FinishedLabel=TapCorrect ist installiert.%n%nDas Symbol findest du unten rechts neben der Uhr (eventuell hinter dem Pfeil ^). Strg+Umschalt+Q schaltet die Vorschläge ein und aus, Strg+Umschalt+W wechselt die Sprache.%n%nProgramme, die schon offen waren, zeigen die Vorschläge nach einem Neustart.
en.FinishedLabel=TapCorrect is installed.%n%nIts icon is at the bottom right next to the clock (possibly behind the ^ arrow). Ctrl+Shift+Q turns suggestions on and off, Ctrl+Shift+W switches the language.%n%nApps that were already open show suggestions after a restart.

[CustomMessages]
de.AutoStart=Mit Windows starten
en.AutoStart=Start with Windows
de.LaunchTray=TapCorrect jetzt starten
en.LaunchTray=Start TapCorrect now
de.OpenGuide=Kurzanleitung öffnen (eine Seite)
en.OpenGuide=Open the quick guide (one page)
de.Shortcuts=Kürzel ausschreiben (mfg wird zu „Mit freundlichen Grüßen“, später in den Einstellungen änderbar)
en.Shortcuts=Write out shortcuts (brgds becomes "Best regards", can be changed later in the settings)

[Tasks]
Name: "autostart"; Description: "{cm:AutoStart}"
; Off unless checked; only turns shortcuts on, never off (the settings window does both).
Name: "shortcuts"; Description: "{cm:Shortcuts}"; Flags: unchecked

[Files]
; regserver: registered after copying, unregistered before uninstalling.
Source: "{#SourceDir}\PredictiveInputTIP.dll"; DestDir: "{app}"; Flags: ignoreversion regserver uninsrestartdelete
Source: "{#SourceDir}\PredictiveInputTray.exe"; DestDir: "{app}"; Flags: ignoreversion uninsrestartdelete
Source: "{#SourceDir}\dictionaries\*"; DestDir: "{app}\dictionaries"; Flags: ignoreversion recursesubdirs
Source: "..\THIRD_PARTY_NOTICES.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\LICENSE"; DestDir: "{app}"; DestName: "LICENSE.txt"; Flags: ignoreversion

[InstallDelete]
; The start menu entry under the old name.
Type: files; Name: "{autoprograms}\PredictiveInput.lnk"

[Icons]
Name: "{autoprograms}\TapCorrect"; Filename: "{app}\PredictiveInputTray.exe"

[Registry]
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "PredictiveInputTray"; ValueData: """{app}\PredictiveInputTray.exe"""; Flags: uninsdeletevalue; Tasks: autostart
; The tray's settings (language, exclusions, ...): removed with it.
Root: HKCU; Subkey: "Software\PredictiveInput"; Flags: uninsdeletekey dontcreatekey
Root: HKCU; Subkey: "Software\PredictiveInput"; ValueType: dword; ValueName: "ExpandShortcuts"; ValueData: 1; Tasks: shortcuts

[Run]
; As the user, not elevated like the installer itself.
Filename: "{app}\PredictiveInputTray.exe"; Description: "{cm:LaunchTray}"; Flags: nowait postinstall runasoriginaluser skipifsilent
; The one-page guide on the website (not on a silent update).
Filename: "https://tapcorrect.com/anleitung"; Description: "{cm:OpenGuide}"; Languages: de; Flags: shellexec nowait postinstall runasoriginaluser skipifsilent
Filename: "https://tapcorrect.com/en/guide"; Description: "{cm:OpenGuide}"; Languages: en; Flags: shellexec nowait postinstall runasoriginaluser skipifsilent
; An update from the tray runs silently: the tray it closed comes back.
Filename: "{app}\PredictiveInputTray.exe"; Flags: nowait runasoriginaluser; Check: WizardSilent

[UninstallDelete]
; Copies an update moved aside (see MoveAside), if still there.
Type: files; Name: "{app}\*.old"
; The learned words - personal data, removed with the app.
Type: filesandordirs; Name: "{localappdata}\PredictiveInput"

[Code]
const
  WM_CLOSE = $0010;
  TrayWindowClass = 'PredictiveInputTrayWindow';
  UninstallKey = 'Software\Microsoft\Windows\CurrentVersion\Uninstall\{36ABD995-0287-4300-A3EF-2D60D7EECFA9}_is1';

// Where this install goes: the folder of the installed copy if that is
// directly under Program Files, otherwise Program Files\TapCorrect. A copy
// an older installer put somewhere else is left where it is: once this one
// is in place its files are neither registered nor started, and deleting
// in a folder other users may be able to change, with administrator
// rights, is what this must not do.
function InstallDir(Param: String): String;
var
  Previous, ProgramFiles: String;
begin
  Result := ExpandConstant('{autopf}\TapCorrect');
  ProgramFiles := ExpandConstant('{autopf}');
  if RegQueryStringValue(HKLM, UninstallKey, 'Inno Setup: App Path', Previous) then
  begin
    Previous := RemoveBackslashUnlessRoot(Trim(Previous));
    if (Pos('..', Previous) = 0) and (Pos('/', Previous) = 0) and
       (CompareText(ExtractFileDir(Previous), ProgramFiles) = 0) then
      Result := Previous;
  end;
end;

// Also over a /DIR= on the command line: the folder is never chosen.
procedure InitializeWizard();
begin
  WizardForm.DirEdit.Text := InstallDir('');
end;

// The tray app of the user running this, closed the way Windows closes it
// (its window gets WM_CLOSE), so its icon goes away too.
procedure StopTray();
var
  I: Integer;
begin
  if FindWindowByClassName(TrayWindowClass) = 0 then
    Exit;
  PostMessage(FindWindowByClassName(TrayWindowClass), WM_CLOSE, 0, 0);
  for I := 1 to 30 do
  begin
    if FindWindowByClassName(TrayWindowClass) = 0 then
      Exit;
    Sleep(100);
  end;
end;

// An update: the old text service is loaded into every running app, and a
// tray may still run (another user's) - neither can be overwritten, but
// both can be renamed. The renamed copy is deleted at the next restart;
// running apps keep the old version until they restart.
procedure MoveAside(const Name: String);
var
  Path, Aside: String;
begin
  Path := ExpandConstant('{app}\' + Name);
  if not FileExists(Path) then
    Exit;
  if DeleteFile(Path) then
    Exit;
  Aside := Path + '.' + GetDateTimeString('yyyymmddhhnnss', #0, #0) + '.old';
  if RenameFile(Path, Aside) then
    RestartReplace(Aside, '');
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if CurStep = ssInstall then
  begin
    StopTray();
    MoveAside('PredictiveInputTIP.dll');
    MoveAside('PredictiveInputTray.exe');
  end;
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep = usUninstall then
    StopTray();
end;

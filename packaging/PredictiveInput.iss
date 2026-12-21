; The installer: dist\TapCorrect-Setup-<version>.exe, built by
; scripts\installer.ps1 with Inno Setup 6 from the Release build that
; scripts\package.ps1 makes (build-release\bin - static C++ runtime, so the
; other PC needs nothing else). Saved as UTF-8 with a BOM, which is how
; Inno Setup reads the German texts correctly.
;
; Installs to Program Files, registers the text service, adds the tray app
; to "Start with Windows" (a task the user can untick) and starts it. The
; files and the text service are always there for the whole PC; the "Who is
; it for?" page (/STARTFOR=me or all in a silent install) chooses whose
; sign-in starts the tray, without which nothing happens.
; Updates and uninstalling never close the user's apps: the text service is
; loaded into every running app, so a file in use is renamed and deleted at
; the next restart instead (as build.ps1 does).
;
; It also registers the update task (src/tray/update_task.h): the tray starts
; it when a newer signed version is out, and it runs this installer silently
; as the local system account with /SYSTEMUPDATE=1 - no prompt, no window.
; Run that way, it leaves out what belongs to a signed-in user (the autostart
; entry, closing and starting the tray): each user's tray sees the new
; version installed and restarts itself on it.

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
de.ForWhomCaption=Für wen?
en.ForWhomCaption=Who is it for?
de.ForWhomDescription=Wer soll TapCorrect auf diesem PC nutzen?
en.ForWhomDescription=Who should use TapCorrect on this PC?
de.ForWhomExplanation=Bei wem TapCorrect nach der Anmeldung von selbst startet. Jeder kann das später in seinen Einstellungen ändern.
en.ForWhomExplanation=For whom TapCorrect starts by itself after signing in. Everyone can change that later in their settings.
de.ForMe=Nur für mich
en.ForMe=Only for me
de.ForAll=Für alle Benutzer dieses PCs
en.ForAll=For all users of this PC
de.WrittenCaption=Ich schreibe auf
en.WrittenCaption=I write in
de.WrittenDescription=In welchen Sprachen schreibst du?
en.WrittenDescription=Which languages do you write in?
de.WrittenExplanation=Nur diese Sprachen werden beim Tippen erkannt, und Strg+Umschalt+W wechselt zwischen ihnen. Später in den Einstellungen änderbar.
en.WrittenExplanation=Only these languages are recognized while you type, and Ctrl+Shift+W switches between them. Can be changed later in the settings.
de.WrittenNone=Wähle mindestens eine Sprache aus.
en.WrittenNone=Choose at least one language.
de.ColorCaption=Farbe
en.ColorCaption=Color
de.ColorDescription=Welche Farbe soll das Wort haben, das die Leertaste nimmt?
en.ColorDescription=Which color should the word have that Space takes?
de.ColorStrong=Kräftige Farben
en.ColorStrong=Strong colors
de.ColorNote=Später in den Einstellungen änderbar.
en.ColorNote=Can be changed later in the settings.
; The preview: what the bar really shows for this text.
de.PreviewText=Das ist schö
en.PreviewText=You hav
de.PreviewTyped="schö"
en.PreviewTyped="hav"
de.PreviewMiddle=schön
en.PreviewMiddle=have
de.PreviewRight=schöne
en.PreviewRight=haven't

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
; Per user: never from the update task, whose "user" is the system account
; (the first install wrote them, and the uninstall log keeps them).
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "PredictiveInputTray"; ValueData: """{app}\PredictiveInputTray.exe"""; Flags: uninsdeletevalue; Tasks: autostart; Check: not IsSystemUpdate and not IsForAll
; For every user of the PC instead; "--autostart" lets each of them switch
; it off for themselves (LanguageState::SetAutoStartEnabled).
Root: HKLM; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "PredictiveInputTray"; ValueData: """{app}\PredictiveInputTray.exe"" --autostart"; Flags: uninsdeletevalue; Tasks: autostart; Check: not IsSystemUpdate and IsForAll
; The tray's settings (language, exclusions, ...): removed with it.
Root: HKCU; Subkey: "Software\PredictiveInput"; Flags: uninsdeletekey dontcreatekey; Check: not IsSystemUpdate
Root: HKCU; Subkey: "Software\PredictiveInput"; ValueType: dword; ValueName: "ExpandShortcuts"; ValueData: 1; Tasks: shortcuts; Check: not IsSystemUpdate
; What the update task did last (LastUpdate): removed with it.
Root: HKLM; Subkey: "Software\PredictiveInput"; Flags: uninsdeletekey dontcreatekey

[Run]
; The update task, for the copy just installed (elevated, like the installer).
Filename: "{app}\PredictiveInputTray.exe"; Parameters: "--register-update-task"; Flags: runhidden waituntilterminated
; As the user, not elevated like the installer itself.
Filename: "{app}\PredictiveInputTray.exe"; Description: "{cm:LaunchTray}"; Flags: nowait postinstall runasoriginaluser skipifsilent
; The one-page guide on the website (not on a silent update).
Filename: "https://tapcorrect.com/anleitung"; Description: "{cm:OpenGuide}"; Languages: de; Flags: shellexec nowait postinstall runasoriginaluser skipifsilent
Filename: "https://tapcorrect.com/en/guide"; Description: "{cm:OpenGuide}"; Languages: en; Flags: shellexec nowait postinstall runasoriginaluser skipifsilent
; A silent install by a user (not the update task, whose tray restarts
; itself): the tray it closed comes back.
Filename: "{app}\PredictiveInputTray.exe"; Flags: nowait runasoriginaluser; Check: WizardSilent and not IsSystemUpdate

[UninstallRun]
Filename: "{app}\PredictiveInputTray.exe"; Parameters: "--unregister-update-task"; Flags: runhidden waituntilterminated; RunOnceId: "UnregisterUpdateTask"

[UninstallDelete]
; Copies an update moved aside (see MoveAside), if still there.
Type: files; Name: "{app}\*.old"
; The update task's downloads, if any are left.
Type: filesandordirs; Name: "{app}\updates"
; The learned words - personal data, removed with the app.
Type: filesandordirs; Name: "{localappdata}\PredictiveInput"

[Code]
const
  WM_CLOSE = $0010;
  TrayWindowClass = 'PredictiveInputTrayWindow';
  UninstallKey = 'Software\Microsoft\Windows\CurrentVersion\Uninstall\{36ABD995-0287-4300-A3EF-2D60D7EECFA9}_is1';

// Run by the update task (src/tray/updater.cpp, InstallAsSystem).
function IsSystemUpdate(): Boolean;
begin
  Result := ExpandConstant('{param:SYSTEMUPDATE|0}') = '1';
end;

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

// The "Who is it for?" page. Set at first as it is now: an installed copy
// that starts for every user stays that way, also in a silent install
// without /STARTFOR.
const
  RunKey = 'Software\Microsoft\Windows\CurrentVersion\Run';
  RunValue = 'PredictiveInputTray';

var
  ForWhomPage: TInputOptionWizardPage;

function StartsForAllNow(): Boolean;
begin
  Result := RegValueExists(HKLM, RunKey, RunValue);
end;

function IsForAll(): Boolean;
begin
  Result := (ForWhomPage <> nil) and (ForWhomPage.SelectedValueIndex = 1);
end;

procedure CreateForWhomPage();
var
  Asked: String;
begin
  ForWhomPage := CreateInputOptionPage(wpSelectDir, CustomMessage('ForWhomCaption'),
    CustomMessage('ForWhomDescription'), CustomMessage('ForWhomExplanation'), True, False);
  ForWhomPage.Add(CustomMessage('ForMe'));
  ForWhomPage.Add(CustomMessage('ForAll'));
  Asked := Lowercase(ExpandConstant('{param:STARTFOR|}'));
  if (Asked = 'all') or ((Asked <> 'me') and StartsForAllNow()) then
    ForWhomPage.SelectedValueIndex := 1
  else
    ForWhomPage.SelectedValueIndex := 0;
end;

// Only one of the two entries stays: both would start the tray twice. With
// "Start with Windows" unticked on the page, neither does.
procedure RemoveOtherAutoStart();
var
  Unticked: Boolean;
begin
  Unticked := not WizardSilent() and not WizardIsTaskSelected('autostart');
  if IsForAll() or Unticked then
    RegDeleteValue(HKCU, RunKey, RunValue);
  if not IsForAll() or Unticked then
    RegDeleteValue(HKLM, RunKey, RunValue);
  // Ticked again by someone who had switched it off for themselves.
  if IsForAll() and WizardIsTaskSelected('autostart') and not WizardSilent() then
    RegDeleteValue(HKCU, 'Software\PredictiveInput', 'AutoStartOff');
end;

// The "I write in" page: one check box per language of the app's table
// (installer.ps1 has AddTapCorrectLanguages written from it). Its bits are the
// tray's "Languages" setting.
// The Windows display language comes first (AddingDisplayLanguage), then
// the others in the table's order, as in the settings window.
var
  WrittenPage: TInputOptionWizardPage;
  LanguageBits: array of Integer;
  LanguageWindowsIds: array of Integer;
  AddingDisplayLanguage: Boolean;

procedure AddLanguage(Index, WindowsLanguage: Integer; const Code, EnglishName, GermanName: String);
var
  Count: Integer;
begin
  if AddingDisplayLanguage <> ((GetUILanguage() and $3FF) = WindowsLanguage) then
    Exit;
  Count := GetArrayLength(LanguageBits);
  SetArrayLength(LanguageBits, Count + 1);
  SetArrayLength(LanguageWindowsIds, Count + 1);
  LanguageBits[Count] := 1 shl Index;
  LanguageWindowsIds[Count] := WindowsLanguage;
  if ActiveLanguage = 'de' then
    WrittenPage.Add(GermanName)
  else
    WrittenPage.Add(EnglishName);
end;

// The "Color" page's choices, from the app's table too (color_page.iss).
var
  ColorNames: array of String;
  ColorSoft, ColorStrong: array of Integer;

procedure AddColor(const EnglishName, GermanName: String; Soft, Strong: Integer);
var
  Count: Integer;
begin
  Count := GetArrayLength(ColorNames);
  SetArrayLength(ColorNames, Count + 1);
  SetArrayLength(ColorSoft, Count + 1);
  SetArrayLength(ColorStrong, Count + 1);
  ColorNames[Count] := EnglishName;
  if ActiveLanguage = 'de' then
    ColorNames[Count] := GermanName;
  ColorSoft[Count] := Soft;
  ColorStrong[Count] := Strong;
end;

#include TablesFile
#include "color_page.iss"

// Whether a keyboard layout of this user is in this language (its primary
// language id). The preload list holds them as hex strings, "00000407".
function HasKeyboardIn(WindowsLanguage: Integer): Boolean;
var
  Names: TArrayOfString;
  I: Integer;
  Layout: String;
begin
  Result := False;
  if not RegGetValueNames(HKCU, 'Keyboard Layout\Preload', Names) then
    Exit;
  for I := 0 to GetArrayLength(Names) - 1 do
  begin
    if RegQueryStringValue(HKCU, 'Keyboard Layout\Preload', Names[I], Layout) and
       ((StrToIntDef('$' + Layout, 0) and $3FF) = WindowsLanguage) then
    begin
      Result := True;
      Exit;
    end;
  end;
end;

// Ticked at first: the Windows display language and the keyboard layouts'
// languages; English if none of them is one the app has.
procedure TickLikeThisPC();
var
  I: Integer;
  Any: Boolean;
begin
  Any := False;
  for I := 0 to GetArrayLength(LanguageBits) - 1 do
  begin
    WrittenPage.Values[I] := ((GetUILanguage() and $3FF) = LanguageWindowsIds[I]) or
      HasKeyboardIn(LanguageWindowsIds[I]);
    Any := Any or WrittenPage.Values[I];
  end;
  if not Any then
    for I := 0 to GetArrayLength(LanguageBits) - 1 do
      if LanguageWindowsIds[I] = $09 then
        WrittenPage.Values[I] := True;
end;

// Shown only when this user has no language setting yet: an update keeps it.
function HasLanguageSetting(): Boolean;
begin
  Result := RegValueExists(HKCU, 'Software\PredictiveInput', 'Languages');
end;

function ShouldSkipPage(PageID: Integer): Boolean;
begin
  Result := (WrittenPage <> nil) and (PageID = WrittenPage.ID) and
    (IsSystemUpdate() or HasLanguageSetting());
  if (ColorPage <> nil) and (PageID = ColorPage.ID) then
    Result := IsSystemUpdate() or HasColorSetting();
end;

function WrittenBits(): Integer;
var
  I: Integer;
begin
  Result := 0;
  for I := 0 to GetArrayLength(LanguageBits) - 1 do
    if WrittenPage.Values[I] then
      Result := Result or LanguageBits[I];
end;

function NextButtonClick(CurPageID: Integer): Boolean;
begin
  Result := True;
  if (WrittenPage <> nil) and (CurPageID = WrittenPage.ID) and (WrittenBits() = 0) then
  begin
    MsgBox(CustomMessage('WrittenNone'), mbError, MB_OK);
    Result := False;
  end;
end;

// The page's first color would get the keyboard focus, and its frame looks
// like a choice next to the chosen one: Next has it instead.
procedure CurPageChanged(CurPageID: Integer);
begin
  if (ColorPage <> nil) and (CurPageID = ColorPage.ID) then
    WizardForm.ActiveControl := WizardForm.NextButton;
end;

// Also over a /DIR= on the command line: the folder is never chosen.
procedure InitializeWizard();
begin
  WizardForm.DirEdit.Text := InstallDir('');
  CreateForWhomPage();
  WrittenPage := CreateInputOptionPage(ForWhomPage.ID, CustomMessage('WrittenCaption'),
    CustomMessage('WrittenDescription'), CustomMessage('WrittenExplanation'), False, False);
  AddingDisplayLanguage := True;
  AddTapCorrectLanguages();
  AddingDisplayLanguage := False;
  AddTapCorrectLanguages();
  TickLikeThisPC();
  AddTapCorrectColors();
  CreateColorPage(WrittenPage.ID);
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
    // The update task can't reach a user's tray (and it renames itself
    // aside like the DLL); each tray restarts on the new version itself.
    if not IsSystemUpdate() then
      StopTray();
    MoveAside('PredictiveInputTIP.dll');
    MoveAside('PredictiveInputTray.exe');
  end;
  if (CurStep = ssPostInstall) and not IsSystemUpdate() then
    RemoveOtherAutoStart();
  // What the "I write in" page shows was chosen there (a silent install
  // never shows it: the tray's defaults stay).
  if (CurStep = ssPostInstall) and not WizardSilent() and not IsSystemUpdate() and
     not HasLanguageSetting() then
    RegWriteDWordValue(HKCU, 'Software\PredictiveInput', 'Languages', WrittenBits());
  if (CurStep = ssPostInstall) and not WizardSilent() and not IsSystemUpdate() and
     not HasColorSetting() then
    SaveChosenColor();
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep = usUninstall then
    StopTray();
end;

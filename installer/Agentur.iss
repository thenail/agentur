; Per-user installer for Agentur: installs into %LOCALAPPDATA%\Programs and
; registers its uninstaller under HKCU, so it needs no admin rights.
;
; Built by build.ps1 -Installer, which passes:
;   /DPlatform=x64|ARM64
;   /DSourceDir=<the build's Agentur folder>
;   /DOutputDir=<where the setup exe goes>
;
; Nothing here needs admin: the app is self-contained (the Windows App SDK
; runtime is in its folder) and uses the hybrid CRT (Directory.Build.props).
; WebView2, which shows the chat, is part of Windows 11; on a Windows 10 without
; it, its own per-user installer is fetched and run (WebView2Missing below).
; The agents' own programs are not part of it: Settings helps with those
; (DESIGN.md section 12).

#ifndef Platform
  #define Platform "x64"
#endif
#ifndef SourceDir
  #define SourceDir "..\build\" + Platform + "\Release\Agentur"
#endif
#ifndef OutputDir
  #define OutputDir "..\build\installer"
#endif

#define AppName "Agentur"
#define AppExe "Agentur.exe"
#define AppPublisher "nagel.se"
#define AppUrl "https://agentur.nagel.se/"
; Identifies the app to Windows across versions: never change it.
#define AppGuid "6BA1D892-1E74-40EE-AD52-828AFD81C44E"
; The notifications' app id (Native\Toasts.h): on the Start menu shortcut.
#define AppUserModelId "nagel.se.Agentur"
#define AppVersion GetVersionNumbersString(SourceDir + "\" + AppExe)

#if Platform == "ARM64"
  #define Arch "arm64"
#else
  #define Arch "x64compatible"
#endif

[Setup]
AppId={{{#AppGuid}}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher={#AppPublisher}
AppPublisherURL={#AppUrl}
AppSupportURL={#AppUrl}
VersionInfoVersion={#AppVersion}
UninstallDisplayName={#AppName}
UninstallDisplayIcon={app}\{#AppExe}

PrivilegesRequired=lowest
DefaultDirName={autopf}\{#AppName}
DisableProgramGroupPage=yes
DisableDirPage=auto
DisableReadyPage=yes

ArchitecturesAllowed={#Arch}
ArchitecturesInstallIn64BitMode={#Arch}
MinVersion=10.0.17763

; Agentur runs in the tray during an upgrade: StopApp ends it first.
CloseApplications=force
RestartApplications=no

WizardStyle=modern dynamic
SetupIconFile=..\src\Agentur\Assets\Agentur.ico
ShowLanguageDialog=auto
LanguageDetectionMethod=uilanguage

OutputDir={#OutputDir}
#if Platform == "ARM64"
OutputBaseFilename=Agentur-setup-ARM64-{#AppVersion}
#else
OutputBaseFilename=Agentur-setup-{#AppVersion}
#endif
Compression=lzma2/max
SolidCompression=yes

; The same languages as the app (src\Agentur\Strings).
[Languages]
Name: "en"; MessagesFile: "compiler:Default.isl"
Name: "da"; MessagesFile: "compiler:Languages\Danish.isl"
Name: "de"; MessagesFile: "compiler:Languages\German.isl"
Name: "es"; MessagesFile: "compiler:Languages\Spanish.isl"
Name: "fi"; MessagesFile: "compiler:Languages\Finnish.isl"
Name: "fr"; MessagesFile: "compiler:Languages\French.isl"
Name: "it"; MessagesFile: "compiler:Languages\Italian.isl"
Name: "ja"; MessagesFile: "compiler:Languages\Japanese.isl"
Name: "ko"; MessagesFile: "compiler:Languages\Korean.isl"
Name: "nb"; MessagesFile: "compiler:Languages\Norwegian.isl"
Name: "nl"; MessagesFile: "compiler:Languages\Dutch.isl"
Name: "pl"; MessagesFile: "compiler:Languages\Polish.isl"
Name: "ptBR"; MessagesFile: "compiler:Languages\BrazilianPortuguese.isl"
Name: "ptPT"; MessagesFile: "compiler:Languages\Portuguese.isl"
Name: "ru"; MessagesFile: "compiler:Languages\Russian.isl"
Name: "sv"; MessagesFile: "compiler:Languages\Swedish.isl"
Name: "tr"; MessagesFile: "compiler:Languages\Turkish.isl"
Name: "zhHans"; MessagesFile: "compiler:Languages\ChineseSimplified.isl"
Name: "zhHant"; MessagesFile: "compiler:Languages\ChineseTraditional.isl"

; The app's own "Start with Windows", so the installer and Settings agree.
[CustomMessages]
en.StartWithWindows=Start with Windows
da.StartWithWindows=Start med Windows
de.StartWithWindows=Mit Windows starten
es.StartWithWindows=Iniciar con Windows
fi.StartWithWindows=Käynnistä Windowsin mukana
fr.StartWithWindows=Démarrer avec Windows
it.StartWithWindows=Avvia con Windows
ja.StartWithWindows=Windows と同時に起動
ko.StartWithWindows=Windows 시작 시 실행
nb.StartWithWindows=Start med Windows
nl.StartWithWindows=Starten met Windows
pl.StartWithWindows=Uruchamiaj z systemem Windows
ptBR.StartWithWindows=Iniciar com o Windows
ptPT.StartWithWindows=Iniciar com o Windows
ru.StartWithWindows=Запускать вместе с Windows
sv.StartWithWindows=Starta med Windows
tr.StartWithWindows=Windows ile başlat
zhHans.StartWithWindows=随 Windows 启动
zhHant.StartWithWindows=隨 Windows 啟動
en.WebView2=Getting Microsoft Edge WebView2, which shows the chat...
sv.WebView2=Hämtar Microsoft Edge WebView2, som visar chatten...

[Tasks]
; On first install only: on an upgrade, what the user has since chosen stands.
Name: "startup"; Description: "{cm:StartWithWindows}"; Check: not IsUpgrade; Flags: unchecked
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
Source: "{#SourceDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs; \
  Excludes: "*.pdb,*.lib,*.exp,*.ilk,\trace.txt,\trace.old.txt,\probe.txt"

[Icons]
; The app id on the shortcut is what lets Windows show its notifications.
Name: "{autoprograms}\{#AppName}"; Filename: "{app}\{#AppExe}"; AppUserModelID: "{#AppUserModelId}"
Name: "{autodesktop}\{#AppName}"; Filename: "{app}\{#AppExe}"; Tasks: desktopicon

[Registry]
; The same value Settings writes (Native\Shell.cpp), so its switch shows it.
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; \
  ValueName: "Agentur"; ValueData: """{app}\{#AppExe}"" --background"; Tasks: startup
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: none; \
  ValueName: "Agentur"; Flags: uninsdeletevalue

[Run]
Filename: "{app}\{#AppExe}"; Description: "{cm:LaunchProgram,{#AppName}}"; Flags: nowait postinstall skipifsilent

[UninstallDelete]
; What the app writes beside itself. The conversations and settings in
; %LOCALAPPDATA% and the worktrees in %USERPROFILE%\.agentur are kept: they
; are the user's.
Type: files; Name: "{app}\trace.txt"
Type: files; Name: "{app}\trace.old.txt"
Type: files; Name: "{app}\probe.txt"

[Code]
function IsUpgrade: Boolean;
begin
  Result := RegValueExists(HKCU,
    'Software\Microsoft\Windows\CurrentVersion\Uninstall\{{#AppGuid}}_is1',
    'UninstallString');
end;

// The WebView2 runtime: per machine (Edge's updater) or per user.
function WebView2Missing: Boolean;
var
  Version: String;
begin
  Result := not ((RegQueryStringValue(HKLM, 'SOFTWARE\WOW6432Node\Microsoft\EdgeUpdate\Clients\{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}', 'pv', Version) and (Version <> '') and (Version <> '0.0.0.0'))
    or (RegQueryStringValue(HKCU, 'Software\Microsoft\EdgeUpdate\Clients\{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}', 'pv', Version) and (Version <> '') and (Version <> '0.0.0.0')));
end;

// Ends the installed copy - the tray host and its window, and with them the
// agents they run - so its files can be replaced or removed. Matched by
// path, so a development build running from elsewhere is left alone.
procedure StopApp;
var
  Exe: String;
  ResultCode: Integer;
begin
  Exe := ExpandConstant('{app}\{#AppExe}');
  StringChangeEx(Exe, '''', '''''', True);
  Exec(ExpandConstant('{sysnative}\WindowsPowerShell\v1.0\powershell.exe'),
    '-NoProfile -NonInteractive -Command "Get-Process Agentur -ErrorAction Ignore | ' +
    'Where-Object Path -eq ''' + Exe + ''' | Stop-Process -Force; ' +
    'Get-Process Agentur -ErrorAction Ignore | Where-Object Path -eq ''' + Exe + ''' | Wait-Process"',
    '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  ResultCode: Integer;
begin
  StopApp;
  Result := '';
  // Windows 10 without WebView2: Microsoft's own bootstrapper installs it
  // for this user. Agentur still installs if it cannot; the chat shows once it is.
  if WebView2Missing then
  begin
    WizardForm.StatusLabel.Caption := CustomMessage('WebView2');
    try
      DownloadTemporaryFile('https://go.microsoft.com/fwlink/p/?LinkId=2124703', 'MicrosoftEdgeWebview2Setup.exe', '', nil);
      Exec(ExpandConstant('{tmp}\MicrosoftEdgeWebview2Setup.exe'), '/silent /install', '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
    except
      Log('WebView2: ' + GetExceptionMessage);
    end;
  end;
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep = usUninstall then
    StopApp;
end;

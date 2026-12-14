#ifndef AppVersion
  #error AppVersion must be passed by the packaging script.
#endif
#ifndef AppSource
  #error AppSource must point to the staged application.
#endif

[Setup]
AppId={{9248A5E4-B676-4290-9D8F-D4EFAF23F098}
AppName=Mica Discord Phoenix
AppVersion={#AppVersion}
VersionInfoVersion={#AppVersion}
VersionInfoDescription=Mica Discord Phoenix Setup
AppPublisher=GregVido
AppPublisherURL=https://github.com/GregVido/Mica-Discord-Phoenix
AppUpdatesURL=https://github.com/GregVido/Mica-Discord-Phoenix/releases/latest
DefaultDirName={localappdata}\Programs\Mica Discord Phoenix
DefaultGroupName=Mica Discord Phoenix
DisableProgramGroupPage=yes
UninstallDisplayIcon={app}\MicaDiscordPhoenix.exe
SetupIconFile=..\assets\logo.ico
WizardStyle=modern
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.22621
AppMutex=Local\MicaDiscordPhoenix.Launcher
CloseApplications=yes
RestartApplications=no
OutputBaseFilename=Mica-Discord-Phoenix-Setup-x64
Compression=lzma2
SolidCompression=yes

[Files]
Source: "{#AppSource}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[InstallDelete]
Type: files; Name: "{app}\launch_phoenix_mica.py"
Type: files; Name: "{app}\phoenix-style.js"
Type: files; Name: "{app}\phoenix-composition.wds"
Type: filesandordirs; Name: "{app}\python"

[Icons]
Name: "{group}\Mica Discord Phoenix Settings"; Filename: "{app}\MicaDiscordPhoenix.exe"
Name: "{group}\Discord with Mica"; Filename: "{app}\MicaDiscordPhoenix.exe"; Parameters: "--discord"

[Run]
Filename: "{app}\MicaDiscordPhoenix.exe"; Parameters: "--refresh-shortcuts"; Flags: runhidden waituntilterminated
Filename: "{app}\MicaDiscordPhoenix.exe"; Description: "Open Mica Discord Phoenix"; Flags: postinstall nowait skipifsilent

[UninstallRun]
Filename: "{app}\MicaDiscordPhoenix.exe"; Parameters: "--remove-shortcuts"; Flags: runhidden waituntilterminated; RunOnceId: "RestoreDiscordShortcuts"

[Code]
function OpenMonitorEvent(Access, InheritHandle: LongWord; Name: String): THandle;
  external 'OpenEventW@kernel32.dll stdcall';
function SignalMonitorEvent(Event: THandle): LongWord;
  external 'SetEvent@kernel32.dll stdcall';
function CloseMonitorEvent(Event: THandle): LongWord;
  external 'CloseHandle@kernel32.dll stdcall';

function PrepareToInstall(var NeedsRestart: Boolean): String;
var StopEvent: THandle;
begin
  Result := '';
  StopEvent := OpenMonitorEvent(2, 0, 'Local\MicaDiscordPhoenix.WatcherStop');
  if StopEvent <> 0 then begin
    SignalMonitorEvent(StopEvent);
    CloseMonitorEvent(StopEvent);
    Sleep(200);
  end;
end;

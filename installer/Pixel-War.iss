; ============================================================================
; Pixel-War Windows Installer Script (Inno Setup 6)
; Lightweight web-launcher setup by default; pass /DFullOffline for full build.
; Installs per-user into {localappdata}\Programs\Pixel-War (no UAC required)
; so automatic launcher & game updates work seamlessly without elevation.
; ============================================================================

#ifndef AppVersion
  #define AppVersion "0.6.0"
#endif

#ifndef SourceRoot
  #define SourceRoot ".."
#endif

#ifndef OutputDir
  #define OutputDir "..\dist\installer"
#endif

#define AppName "Pixel-War"
#define AppPublisher "Pixel-War"
#define AppExeName "Pixel-War-Launcher.exe"
#define AutostartRegValue "Pixel-War Launcher"

[Setup]
AppId={{8F6C2C4E-7F9A-4D7E-A49E-49A0B6C1D8E2}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher={#AppPublisher}
AppPublisherURL=https://github.com/m1oky-TEAM/Pixel-War
AppSupportURL=https://github.com/m1oky-TEAM/Pixel-War/issues
DefaultDirName={localappdata}\Programs\Pixel-War
DefaultGroupName={#AppName}
DisableDirPage=no
DisableProgramGroupPage=yes
AllowNoIcons=yes
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
SetupIconFile={#SourceRoot}\assets\branding\pixel-war_logo.ico
UninstallDisplayIcon={app}\{#AppExeName}
UninstallDisplayName={#AppName}
OutputDir={#OutputDir}
OutputBaseFilename=Pixel-War-Setup
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
CloseApplications=yes
RestartApplications=no
ChangesEnvironment=no

[Languages]
Name: "russian"; MessagesFile: "compiler:Languages\Russian.isl"
Name: "english"; MessagesFile: "compiler:Default.isl"

[CustomMessages]
russian.CreateDesktopIcon=Создать ярлык на рабочем столе
english.CreateDesktopIcon=Create a desktop shortcut
russian.AutostartTask=Запускать лаунчер автоматически при входе в Windows (в трее)
english.AutostartTask=Start launcher automatically when signing in to Windows (in tray)
russian.LaunchAfterInstall=Запустить Pixel-War Launcher
english.LaunchAfterInstall=Launch Pixel-War Launcher
russian.KeepSavesPrompt=Найдены сохранения Pixel-War:%n%1%n%nУдалить файлы сохранений?%nВыберите «Нет», чтобы оставить сохранения на диске.
english.KeepSavesPrompt=Pixel-War saved games were found:%n%1%n%nDelete saved game files?%nSelect "No" to keep your saves on disk.

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"
Name: "autostart"; Description: "{cm:AutostartTask}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
Source: "{#SourceRoot}\Pixel-War-Launcher.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#SourceRoot}\launcher_config.json"; DestDir: "{app}"; Flags: ignoreversion
#ifdef FullOffline
Source: "{#SourceRoot}\game.pck"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#SourceRoot}\pixelwar_core.gdextension"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#SourceRoot}\bin\libpixelwar_core.windows.template_release.x86_64.dll"; DestDir: "{app}\bin"; Flags: ignoreversion
Source: "{#SourceRoot}\runtime\godot\*"; DestDir: "{app}\runtime\godot"; Flags: ignoreversion recursesubdirs createallsubdirs skipifsourcedoesntexist
#endif

[Icons]
Name: "{autoprograms}\{#AppName}"; Filename: "{app}\{#AppExeName}"
Name: "{autodesktop}\{#AppName}"; Filename: "{app}\{#AppExeName}"; Tasks: desktopicon

[Registry]
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "{#AutostartRegValue}"; ValueData: """{app}\{#AppExeName}"" --tray"; Tasks: autostart; Flags: uninsdeletevalue

[Run]
Filename: "{app}\{#AppExeName}"; Description: "{cm:LaunchAfterInstall}"; Flags: nowait postinstall skipifsilent

[UninstallDelete]
; Remove launcher-downloaded runtime, game pack, native DLL and download cache inside install dir.
; Never touch user://saves (%APPDATA%\Godot\app_userdata\Pixel-War\saves) or {app}\saves automatically!
Type: files; Name: "{app}\game.pck"
Type: files; Name: "{app}\pixelwar_core.gdextension"
Type: files; Name: "{app}\Pixel-War-Launcher.exe.old"
Type: files; Name: "{app}\launcher_override.json"
Type: filesandordirs; Name: "{app}\bin"
Type: filesandordirs; Name: "{app}\runtime"
Type: filesandordirs; Name: "{app}\cache"
Type: filesandordirs; Name: "{app}\user_data"

[Code]
procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  RegVal: String;
  AppLauncherPath: String;
  UserSavesDir: String;
  LocalSavesDir: String;
  PromptPaths: String;
begin
  if CurUninstallStep = usUninstall then
  begin
    { Always clean up HKCU autostart value if it points to this installation (even if enabled later in launcher settings) }
    if RegQueryStringValue(HKCU, 'Software\Microsoft\Windows\CurrentVersion\Run', '{#AutostartRegValue}', RegVal) then
    begin
      AppLauncherPath := Lowercase(ExpandConstant('{app}\{#AppExeName}'));
      if (Pos(AppLauncherPath, Lowercase(RegVal)) > 0) or (Pos('pixel-war-launcher.exe', Lowercase(RegVal)) > 0) then
      begin
        RegDeleteValue(HKCU, 'Software\Microsoft\Windows\CurrentVersion\Run', '{#AutostartRegValue}');
      end;
    end;
  end
  else if CurUninstallStep = usPostUninstall then
  begin
    { Never delete saves in silent mode; in interactive mode preserve by default unless user explicitly agrees }
    if not UninstallSilent then
    begin
      UserSavesDir := ExpandConstant('{userappdata}\Godot\app_userdata\Pixel-War\saves');
      LocalSavesDir := ExpandConstant('{app}\saves');
      PromptPaths := '';
      if DirExists(UserSavesDir) then
        PromptPaths := UserSavesDir;
      if DirExists(LocalSavesDir) then
      begin
        if PromptPaths <> '' then
          PromptPaths := PromptPaths + #13#10 + LocalSavesDir
        else
          PromptPaths := LocalSavesDir;
      end;

      if PromptPaths <> '' then
      begin
        if MsgBox(FmtMessage(CustomMessage('KeepSavesPrompt'), [PromptPaths]),
                  mbConfirmation, MB_YESNO or MB_DEFBUTTON2) = IDYES then
        begin
          if DirExists(UserSavesDir) then
            DelTree(UserSavesDir, True, True, True);
          if DirExists(LocalSavesDir) then
            DelTree(LocalSavesDir, True, True, True);
        end;
      end;
    end;
  end;
end;

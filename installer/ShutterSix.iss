#ifndef AppVersion
  #define AppVersion "0.11.1"
#endif

#define AppName "ShutterSix"
#define AppPublisher "ShutterSix (GPL-3.0 fork of PEVsufferer/ViceCam)"
#define AppURL "https://github.com/t12lve/ShutterSix"

; package_release.ps1 gives CompanionExe when the companion app is built. Its folder does not depend on the launcher.
#define CompanionDir "{autopf}\ShutterSix Companion"

[Setup]
AppId={{7E8A42C1-4F91-4A6D-9B27-6D52B31C80E6}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} v{#AppVersion}
AppPublisher={#AppPublisher}
AppPublisherURL={#AppURL}
AppSupportURL={#AppURL}
AppUpdatesURL={#AppURL}
DefaultDirName={code:GetDefaultGameDir}
DirExistsWarning=no
; Always ask for the folder: a player can have several launchers
DisableDirPage=no
DisableProgramGroupPage=yes
DisableWelcomePage=no
LicenseFile=..\LICENSE
SetupIconFile=..\assets\app.ico
UninstallDisplayName={#AppName}
UninstallDisplayIcon={app}\ShutterSix_Docs\app.ico
OutputDir=..\dist
OutputBaseFilename=ShutterSix-Setup-v{#AppVersion}
Compression=lzma2/ultra64
SolidCompression=yes
WizardStyle=modern dark
WizardImageFile=wizard_sidebar.bmp,wizard_sidebar@2x.bmp
WizardSmallImageFile=wizard_small.bmp,wizard_small@2x.bmp
WizardImageBackColor=#16181B
WizardSmallImageBackColor=#16181B
WizardImageStretch=yes
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Types]
Name: "full"; Description: "Full installation (recommended — includes ShutterSixPLUS)"
Name: "compact"; Description: "Core + ReShade Pipe + Starter LUTs"
Name: "custom"; Description: "Custom installation"; Flags: iscustom

[Components]
Name: "Core"; Description: "ShutterSix Core (ShutterSix.asi)"; Types: full compact custom; Flags: fixed
Name: "ReShadeRuntime"; Description: "ReShade 6.9.1 Add-on Support (pre-configured dxgi.dll + preset)"; Types: full compact
Name: "ReShade"; Description: "ReShade 6.8+ Pipe & Optics Shader (ShutterSix_Pipe.addon64 + ShutterSix_Optics.fx)"; Types: full compact
Name: "StarterLUTs"; Description: "Starter .cube LUTs (5 calibrated 33-cube LUTs)"; Types: full compact
Name: "ShutterSixPLUS"; Description: "ShutterSixPLUS — 40 Curated GTA VI LUTs (Free Forever)"; Types: full
Name: "McpServer"; Description: "ShutterSIX MCP — Local AI Photographer Server (Beta, 100% Free)"; Types: full compact
#ifdef CompanionExe
Name: "Companion"; Description: "ShutterSix Companion — Desktop App for a Second Screen (English / French)"; Types: full

[Tasks]
Name: "companiondesktop"; Description: "Create a desktop shortcut for ShutterSix Companion"; Components: Companion

[Icons]
Name: "{autoprograms}\ShutterSix Companion"; Filename: "{#CompanionDir}\ShutterSix-Companion.exe"; Components: Companion
Name: "{autodesktop}\ShutterSix Companion"; Filename: "{#CompanionDir}\ShutterSix-Companion.exe"; Tasks: companiondesktop
#endif

[Files]
; Core ASI (installed into plugins\ with VISE, into mods\ without it)
Source: "..\build\Release\ShutterSix.asi"; DestDir: "{code:GetAsiInstallDir}"; Components: Core; Flags: ignoreversion

; ReShade 6.9.1 Add-on Support runtime (safe: never overwrites non-ReShade dxgi.dll)
Source: "..\third_party\reshade_runtime\ReShade64.dll"; DestDir: "{app}"; DestName: "dxgi.dll"; Components: ReShadeRuntime; Check: CanInstallReShadeDxgi; Flags: ignoreversion
Source: "reshade_preset\ReShade.ini"; DestDir: "{app}"; Components: ReShadeRuntime; Flags: onlyifdoesntexist
Source: "reshade_preset\ShutterSix_Default.ini"; DestDir: "{app}"; Components: ReShadeRuntime; Flags: onlyifdoesntexist
Source: "..\third_party\reshade_runtime\ReShade.fxh"; DestDir: "{app}\reshade-shaders\Shaders"; Components: ReShadeRuntime; Flags: ignoreversion
Source: "..\third_party\reshade_runtime\ReShadeUI.fxh"; DestDir: "{app}\reshade-shaders\Shaders"; Components: ReShadeRuntime; Flags: ignoreversion

; ReShade 6.8+ companion add-on & FX shader
Source: "..\build\Release\ShutterSix_Pipe.addon64"; DestDir: "{app}"; Components: ReShade; Flags: ignoreversion
Source: "..\shaders\ShutterSix_Optics.fx"; DestDir: "{app}\reshade-shaders\Shaders"; Components: ReShade; Flags: ignoreversion

; Starter LUTs (5 calibrated .cube files)
Source: "..\assets\luts\starter\*.cube"; DestDir: "{localappdata}\ShutterSix\luts\starter"; Components: StarterLUTs; Flags: ignoreversion

; ShutterSixPLUS optional pack (40 curated .cube LUTs + manifest.json — Free Forever, default ON)
Source: "..\assets\luts\ShutterSixPLUS\*"; DestDir: "{localappdata}\ShutterSix\luts\ShutterSixPLUS"; Components: ShutterSixPLUS; Flags: ignoreversion

; License, attribution & uninstaller icon
Source: "..\LICENSE"; DestDir: "{app}\ShutterSix_Docs"; Components: Core; Flags: ignoreversion
Source: "..\THIRD_PARTY_NOTICES.md"; DestDir: "{app}\ShutterSix_Docs"; Components: Core; Flags: ignoreversion
Source: "..\assets\app.ico"; DestDir: "{app}\ShutterSix_Docs"; Components: Core; Flags: ignoreversion
Source: "..\docs\GUIDE.html"; DestDir: "{app}\ShutterSix_Docs"; Components: Core; Flags: ignoreversion
Source: "..\docs\MCP_GUIDE_EN.md"; DestDir: "{app}\ShutterSix_Docs"; Components: Core; Flags: ignoreversion
Source: "..\docs\MCP_GUIDE_FR.md"; DestDir: "{app}\ShutterSix_Docs"; Components: Core; Flags: ignoreversion
Source: "..\docs\media\mcp-onecall-portrait.jpg"; DestDir: "{app}\ShutterSix_Docs\media"; Components: Core; Flags: ignoreversion
Source: "..\docs\media\mcp-studio-lights-3x.jpg"; DestDir: "{app}\ShutterSix_Docs\media"; Components: Core; Flags: ignoreversion
Source: "..\docs\media\stdln-nr-sunset-portrait-2x.jpg"; DestDir: "{app}\ShutterSix_Docs\media"; Components: Core; Flags: ignoreversion
Source: "..\docs\media\stdln-nr-split-compare.jpg"; DestDir: "{app}\ShutterSix_Docs\media"; Components: Core; Flags: ignoreversion

; Optional ShutterSIX MCP server (local-only stdio Python bridge for AI agents)
Source: "..\tools\shuttersix-mcp\*.py"; DestDir: "{app}\ShutterSix_MCP"; Components: McpServer; Flags: ignoreversion
Source: "..\tools\shuttersix-mcp\requirements.txt"; DestDir: "{app}\ShutterSix_MCP"; Components: McpServer; Flags: ignoreversion
Source: "..\tools\shuttersix-mcp\pyproject.toml"; DestDir: "{app}\ShutterSix_MCP"; Components: McpServer; Flags: ignoreversion
Source: "..\tools\shuttersix-mcp\configs\*"; DestDir: "{app}\ShutterSix_MCP\configs"; Components: McpServer; Flags: ignoreversion

#ifdef CompanionExe
; Companion app
Source: "{#CompanionExe}"; DestDir: "{#CompanionDir}"; DestName: "ShutterSix-Companion.exe"; Components: Companion; Flags: ignoreversion
Source: "..\companion\THIRD-PARTY.txt"; DestDir: "{#CompanionDir}"; Components: Companion; Flags: ignoreversion
#endif

[InstallDelete]
; A shader file of an older version, no longer used
Type: files; Name: "{app}\reshade-shaders\Shaders\ShutterSix_Stage.fxh"
; The mod in the other folder: Setup 0.11.0 could put it in mods\ although VISE was there
Type: files; Name: "{code:GetOtherAsiDir}\ShutterSix.asi"

[UninstallDelete]
Type: filesandordirs; Name: "{app}\ShutterSix_Docs"
Type: filesandordirs; Name: "{app}\ShutterSix_MCP"

[Run]
Filename: "{app}\ShutterSix_Docs\GUIDE.html"; Description: "Open the ShutterSix User Guide (HTML)"; Flags: postinstall shellexec nowait skipifsilent
Filename: "https://streamlabs.com/t12lve/tip"; Description: "Support ShutterSix - open optional donation page (any amount)"; Flags: postinstall shellexec nowait skipifsilent unchecked

[Code]
var
  ModePage: TWizardPage;
  DetectLabel: TNewStaticText;
  RadioVodka: TNewRadioButton;
  RadioVise: TNewRadioButton;
  ReShadeWarnShown: Boolean;
  ForeignDxgiWarnShown: Boolean;
  AutoDetectedDir: string;
  DetectionDone: Boolean;

function HasLauncherMarkers(Dir: string): Boolean;
begin
  Result :=
    FileExists(AddBackslash(Dir) + 'vodka.exe') or
    FileExists(AddBackslash(Dir) + 'vodka-launcher.exe') or
    FileExists(AddBackslash(Dir) + 'tequila.exe') or
    FileExists(AddBackslash(Dir) + 'tequila-launcher.exe') or
    FileExists(AddBackslash(Dir) + 'beddie-launcher.exe') or
    FileExists(AddBackslash(Dir) + 'darner.exe') or
    FileExists(AddBackslash(Dir) + '.vodka-install.lock');
end;

function HasViseMarkers(Dir: string): Boolean;
begin
  Result := FileExists(AddBackslash(Dir) + 'vise_core.dll');
end;

function IsSkippedRootDir(Name: string): Boolean;
var
  L: string;
begin
  L := Lowercase(Name);
  Result :=
    (L = '.') or (L = '..') or
    (L = 'windows') or (L = 'program files') or (L = 'program files (x86)') or
    (L = 'programdata') or (L = '$recycle.bin') or (L = 'system volume information') or
    (L = 'perflogs') or (L = 'recovery') or (L = 'users') or
    (L = 'msocache') or (L = 'intel') or (L = 'amd') or (L = 'nvidia') or
    (L = '$winreagent') or (L = 'documents and settings');
end;

function TryCheckCandidate(Dir: string; var FoundDir: string): Boolean;
begin
  Result := False;
  if not DirExists(Dir) then Exit;
  if HasLauncherMarkers(Dir) or HasViseMarkers(Dir) then
  begin
    FoundDir := RemoveBackslashUnlessRoot(Dir);
    Result := True;
  end;
end;

function ScanUninstallKey(RootKey: Integer; var FoundDir: string): Boolean;
var
  SubKeys: TArrayOfString;
  I: Integer;
  KeyPath, DisplayName, InstallLoc: string;
begin
  Result := False;
  if not RegGetSubkeyNames(RootKey, 'Software\Microsoft\Windows\CurrentVersion\Uninstall', SubKeys) then
    Exit;
  for I := 0 to GetArrayLength(SubKeys) - 1 do
  begin
    KeyPath := 'Software\Microsoft\Windows\CurrentVersion\Uninstall\' + SubKeys[I];
    DisplayName := '';
    RegQueryStringValue(RootKey, KeyPath, 'DisplayName', DisplayName);
    if (Pos('vodka', Lowercase(DisplayName)) > 0) or
       (Pos('tequila', Lowercase(DisplayName)) > 0) or
       (Pos('beddie', Lowercase(DisplayName)) > 0) or
       (Pos('darner', Lowercase(DisplayName)) > 0) or
       (Pos('vise', Lowercase(DisplayName)) > 0) or
       (Pos('grand theft auto vi', Lowercase(DisplayName)) > 0) then
    begin
      InstallLoc := '';
      if RegQueryStringValue(RootKey, KeyPath, 'InstallLocation', InstallLoc) and (InstallLoc <> '') then
      begin
        if TryCheckCandidate(RemoveBackslashUnlessRoot(InstallLoc), FoundDir) then
        begin
          Result := True;
          Exit;
        end;
      end;
    end;
  end;
end;

function ScanDriveTwoLevels(DriveRoot: string; var FoundDir: string): Boolean;
var
  Rec1, Rec2: TFindRec;
  Dir1, Dir2: string;
begin
  Result := False;
  if not FindFirst(DriveRoot + '*', Rec1) then Exit;
  try
    repeat
      if ((Rec1.Attributes and FILE_ATTRIBUTE_DIRECTORY) <> 0) and (not IsSkippedRootDir(Rec1.Name)) then
      begin
        Dir1 := DriveRoot + Rec1.Name;
        if TryCheckCandidate(Dir1, FoundDir) then
        begin
          Result := True;
          Exit;
        end;
        if FindFirst(Dir1 + '\*', Rec2) then
        begin
          try
            repeat
              if ((Rec2.Attributes and FILE_ATTRIBUTE_DIRECTORY) <> 0) and (not IsSkippedRootDir(Rec2.Name)) then
              begin
                Dir2 := Dir1 + '\' + Rec2.Name;
                if TryCheckCandidate(Dir2, FoundDir) then
                begin
                  Result := True;
                  Exit;
                end;
              end;
            until not FindNext(Rec2);
          finally
            FindClose(Rec2);
          end;
        end;
      end;
    until not FindNext(Rec1);
  finally
    FindClose(Rec1);
  end;
end;

procedure RunAutoDetection();
var
  DriveIdx: Integer;
  DriveRoot: string;
  Candidates: array[0..8] of string;
  I: Integer;
begin
  if DetectionDone then Exit;
  DetectionDone := True;
  AutoDetectedDir := '';

  { 1. Check uninstall registry keys }
  if ScanUninstallKey(HKCU, AutoDetectedDir) then Exit;
  if ScanUninstallKey(HKLM, AutoDetectedDir) then Exit;

  { 2. Scan existing drives up to 2 directory levels for launcher / VISE markers }
  for DriveIdx := Ord('C') to Ord('Z') do
  begin
    DriveRoot := Chr(DriveIdx) + ':\';
    if DirExists(DriveRoot) then
    begin
      if ScanDriveTwoLevels(DriveRoot, AutoDetectedDir) then Exit;
    end;
  end;

  { 3. Fallback common GTA VI paths }
  Candidates[0] := 'C:\Program Files\Rockstar Games\Grand Theft Auto VI';
  Candidates[1] := 'D:\Program Files\Rockstar Games\Grand Theft Auto VI';
  Candidates[2] := 'C:\Program Files (x86)\Steam\steamapps\common\Grand Theft Auto VI';
  Candidates[3] := 'D:\SteamLibrary\steamapps\common\Grand Theft Auto VI';
  Candidates[4] := 'E:\SteamLibrary\steamapps\common\Grand Theft Auto VI';
  Candidates[5] := 'C:\Program Files\Epic Games\GrandTheftAutoVI';
  Candidates[6] := 'C:\Games\Grand Theft Auto VI';
  Candidates[7] := 'D:\Games\Grand Theft Auto VI';
  Candidates[8] := 'E:\Games\Grand Theft Auto VI';

  for I := 0 to GetArrayLength(Candidates) - 1 do
  begin
    if DirExists(Candidates[I]) then
    begin
      AutoDetectedDir := Candidates[I];
      Exit;
    end;
  end;
end;

function GetDefaultGameDir(Param: string): string;
begin
  RunAutoDetection();
  if AutoDetectedDir <> '' then
    Result := AutoDetectedDir
  else
    Result := 'C:\Games\Grand Theft Auto VI';
end;

function HasReShade(Dir: string): Boolean;
begin
  Result :=
    FileExists(AddBackslash(Dir) + 'ReShade.ini') or
    FileExists(AddBackslash(Dir) + 'ReShade64.dll') or
    FileExists(AddBackslash(Dir) + 'dxgi.dll') or
    DirExists(AddBackslash(Dir) + 'reshade-shaders');
end;

function CanInstallReShadeDxgi(): Boolean;
var
  DxgiPath: string;
  Desc: string;
begin
  DxgiPath := AddBackslash(WizardDirValue) + 'dxgi.dll';
  if not FileExists(DxgiPath) then
  begin
    Result := True;
    Exit;
  end;
  { Safe update only if the existing dxgi.dll is already ReShade; never clobber unknown proxies }
  Desc := '';
  if GetVersionNumbersString(DxgiPath, Desc) then
  begin
    Result :=
      FileExists(AddBackslash(WizardDirValue) + 'ReShade.ini') or
      DirExists(AddBackslash(WizardDirValue) + 'reshade-shaders');
  end
  else
  begin
    Result := False;
  end;
end;

function StripSubfolderLeaf(RawDir: string; var DetectedLeaf: string): string;
var
  Trimmed, Leaf, Parent: string;
begin
  DetectedLeaf := '';
  Trimmed := RemoveBackslashUnlessRoot(Trim(RawDir));
  Leaf := Lowercase(ExtractFileName(Trimmed));
  if (Leaf = 'mods') or (Leaf = 'plugins') then
  begin
    Parent := ExtractFileDir(Trimmed);
    if (Parent <> '') and (Parent <> Trimmed) then
    begin
      DetectedLeaf := Leaf;
      Result := RemoveBackslashUnlessRoot(Parent);
      Exit;
    end;
  end;
  Result := Trimmed;
end;

function DetectRuntimeMode(Dir: string): string;
begin
  if HasViseMarkers(Dir) or DirExists(AddBackslash(Dir) + 'plugins') then
    Result := 'VISE'
  else
    Result := 'VODKA';
end;

function GetSelectedRuntimeMode(): string;
begin
  if RadioVise.Checked then
    Result := 'VISE'
  else
    Result := 'VODKA';
end;

function GetAsiInstallDir(Param: string): string;
begin
  if GetSelectedRuntimeMode() = 'VISE' then
    Result := AddBackslash(WizardDirValue) + 'plugins'
  else
    Result := AddBackslash(WizardDirValue) + 'mods';
end;

function GetOtherAsiDir(Param: string): string;
begin
  if GetSelectedRuntimeMode() = 'VISE' then
    Result := AddBackslash(WizardDirValue) + 'mods'
  else
    Result := AddBackslash(WizardDirValue) + 'plugins';
end;

{ The line below the folder follows the folder }
procedure ShowDetection(Sender: TObject);
var
  Dir, Leaf: string;
begin
  Dir := StripSubfolderLeaf(WizardForm.DirEdit.Text, Leaf);
  if not (HasLauncherMarkers(Dir) or HasViseMarkers(Dir)) then
    DetectLabel.Caption :=
      'No launcher found in this folder. Select the folder of Tequila, Beddie, Darner or VODKA ' +
      '(or its mods\ / plugins\ folder — ShutterSix will handle it).'
  else if DetectRuntimeMode(Dir) = 'VISE' then
    DetectLabel.Caption := 'Launcher found, with VISE: ShutterSix.asi goes into plugins\'
  else
    DetectLabel.Caption := 'Launcher found, without VISE: ShutterSix.asi goes into mods\';
end;

procedure InitializeWizard();
var
  NoteLabel: TNewStaticText;
begin
  ReShadeWarnShown := False;
  ForeignDxgiWarnShown := False;
  RunAutoDetection();

  { Ensure sidebar & header images scale and stay centered at all DPIs }
  WizardForm.WizardBitmapImage.Stretch := True;
  WizardForm.WizardBitmapImage.Center := True;
  WizardForm.WizardBitmapImage.BackColor := $001B1816;
  WizardForm.WizardBitmapImage2.Stretch := True;
  WizardForm.WizardBitmapImage2.Center := True;
  WizardForm.WizardBitmapImage2.BackColor := $001B1816;
  WizardForm.WizardSmallBitmapImage.Stretch := True;
  WizardForm.WizardSmallBitmapImage.Center := True;
  WizardForm.WizardSmallBitmapImage.BackColor := $001B1816;

  { Clear status line directly on wpSelectDir }
  DetectLabel := TNewStaticText.Create(WizardForm);
  DetectLabel.Parent := WizardForm.SelectDirPage;
  DetectLabel.AutoSize := False;
  DetectLabel.WordWrap := True;
  DetectLabel.Left := WizardForm.DirEdit.Left;
  DetectLabel.Top := WizardForm.DirEdit.Top + WizardForm.DirEdit.Height + ScaleY(12);
  DetectLabel.Width := WizardForm.SelectDirPage.ClientWidth - WizardForm.DirEdit.Left - ScaleX(4);
  DetectLabel.Height := ScaleY(46);
  WizardForm.DirEdit.OnChange := @ShowDetection;
  ShowDetection(nil);

  ModePage := CreateCustomPage(
    wpSelectDir,
    'Runtime Mode',
    'Confirm how ShutterSix.asi should be installed in your game folder.'
  );

  RadioVodka := TNewRadioButton.Create(ModePage);
  RadioVodka.Parent := ModePage.Surface;
  RadioVodka.Caption := 'Without VISE (Tequila, Beddie, Darner, VODKA) — install into <GameDir>\mods\';
  RadioVodka.Left := 0;
  RadioVodka.Top := ScaleY(16);
  RadioVodka.Width := ModePage.SurfaceWidth;

  RadioVise := TNewRadioButton.Create(ModePage);
  RadioVise.Parent := ModePage.Surface;
  RadioVise.Caption := 'With VISE (any launcher) — install into <GameDir>\plugins\';
  RadioVise.Left := 0;
  RadioVise.Top := ScaleY(48);
  RadioVise.Width := ModePage.SurfaceWidth;

  if DetectRuntimeMode(WizardDirValue) = 'VISE' then
    RadioVise.Checked := True
  else
    RadioVodka.Checked := True;

  NoteLabel := TNewStaticText.Create(ModePage);
  NoteLabel.Parent := ModePage.Surface;
  NoteLabel.AutoSize := False;
  NoteLabel.WordWrap := True;
  NoteLabel.Left := 0;
  NoteLabel.Top := ScaleY(96);
  NoteLabel.Width := ModePage.SurfaceWidth;
  NoteLabel.Height := ScaleY(60);
  NoteLabel.Caption :=
    'LUT packs are stored locally in %LOCALAPPDATA%\ShutterSix\luts\ ' +
    'so your game directory stays clean. Zero telemetry. Zero network calls.';
end;

function NextButtonClick(CurPageID: Integer): Boolean;
var
  DetectedLeaf, NormalizedDir: string;
begin
  Result := True;

  if CurPageID = wpSelectDir then
  begin
    NormalizedDir := StripSubfolderLeaf(WizardForm.DirEdit.Text, DetectedLeaf);
    if DetectedLeaf <> '' then
    begin
      WizardForm.DirEdit.Text := NormalizedDir;
      if DetectedLeaf = 'plugins' then
        RadioVise.Checked := True
      else
        RadioVodka.Checked := True;
      MsgBox(
        'You selected the "' + DetectedLeaf + '\" subfolder.' + #13#10 + #13#10 +
        'ShutterSix has automatically set the game root folder to:' + #13#10 +
        NormalizedDir + #13#10 + #13#10 +
        'ShutterSix.asi will be placed in "' + AddBackslash(NormalizedDir) + DetectedLeaf + '\". ' +
        'ReShade files and the uninstaller will be placed at the game root.',
        mbInformation,
        MB_OK
      );
    end
    else
    begin
      if DetectRuntimeMode(NormalizedDir) = 'VISE' then
        RadioVise.Checked := True
      else
        RadioVodka.Checked := True;
    end;
  end;

  if (CurPageID = wpSelectComponents) and
     WizardIsComponentSelected('ReShade') and
     (not WizardIsComponentSelected('ReShadeRuntime')) and
     (not ReShadeWarnShown) and
     (not HasReShade(WizardDirValue)) then
  begin
    ReShadeWarnShown := True;
    MsgBox(
      'ReShade was not detected in the selected game folder.' + #13#10 + #13#10 +
      'ShutterSix_Pipe.addon64 and ShutterSix_Optics.fx can still be installed safely; ' +
      'they remain inactive until ReShade 6.8+ is installed. Without ReShade, ShutterSix ' +
      'automatically uses its built-in Standalone DX12 interface.',
      mbInformation,
      MB_OK
    );
  end;

  if (CurPageID = wpSelectComponents) and
     WizardIsComponentSelected('ReShadeRuntime') and
     FileExists(AddBackslash(WizardDirValue) + 'dxgi.dll') and
     (not CanInstallReShadeDxgi()) and
     (not ForeignDxgiWarnShown) then
  begin
    ForeignDxgiWarnShown := True;
    MsgBox(
      'An existing dxgi.dll was found in the selected game folder, and it does not appear to be ReShade.' + #13#10 + #13#10 +
      'To keep that dxgi.dll safe, Setup will NOT overwrite it and will skip the bundled ReShade 6.9.1 runtime (dxgi.dll). ' +
      'ShutterSix still works without ReShade via its built-in Standalone DX12 interface.' + #13#10 + #13#10 +
      'To enable ReShade 6.9.1 Add-on Support, back up or remove the existing dxgi.dll, then run Setup again.',
      mbInformation,
      MB_OK
    );
  end;
end;

function UpdateReadyMemo(Space, NewLine, MemoUserInfoInfo, MemoDirInfo,
  MemoTypeInfo, MemoComponentsInfo, MemoGroupInfo, MemoTasksInfo: string): string;
var
  ModeLabel, AsiPath: string;
begin
  if RadioVise.Checked then
    ModeLabel := 'With VISE (plugins\)'
  else
    ModeLabel := 'Without VISE (mods\)';

  AsiPath := AddBackslash(GetAsiInstallDir('')) + 'ShutterSix.asi';

  Result :=
    MemoDirInfo + NewLine + NewLine +
    'Runtime mode:' + NewLine + Space + ModeLabel + NewLine +
    Space + 'ShutterSix.asi -> ' + AsiPath + NewLine + NewLine +
    MemoTypeInfo + NewLine + NewLine +
    MemoComponentsInfo + NewLine + NewLine +
    'LUT storage:' + NewLine + Space + ExpandConstant('{localappdata}\ShutterSix\luts\');

#ifdef CompanionExe
  if MemoTasksInfo <> '' then
    Result := Result + NewLine + NewLine + MemoTasksInfo;
  if WizardIsComponentSelected('Companion') then
    Result := Result + NewLine + NewLine +
      'ShutterSix Companion:' + NewLine +
      Space + 'To connect it, tick "Local MCP Bridge" in the Capture tab of ShutterSix, in the game.';
#endif
end;

#ifdef CompanionExe
{ Closing its window leaves the app in the tray: ask it to quit, so that its file is free }
procedure CloseCompanion();
var
  Exe: string;
  ResultCode, I: Integer;
begin
  Exe := ExpandConstant('{#CompanionDir}\ShutterSix-Companion.exe');
  if (not FileExists(Exe)) or (not CheckForMutexes('com.shuttersix.companion-sim')) then Exit;
  Exec(Exe, '--quit', '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
  I := 0;
  while CheckForMutexes('com.shuttersix.companion-sim') and (I < 50) do
  begin
    Sleep(100);
    I := I + 1;
  end;
end;

function PrepareToInstall(var NeedsRestart: Boolean): string;
begin
  Result := '';
  if WizardIsComponentSelected('Companion') then CloseCompanion();
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep = usUninstall then CloseCompanion();
end;
#endif

procedure PatchIniValue(const FilePath, OldLine, NewLine: string);
var
  Lines: TArrayOfString;
  I: Integer;
  Changed: Boolean;
begin
  if not FileExists(FilePath) then Exit;
  if not LoadStringsFromFile(FilePath, Lines) then Exit;
  Changed := False;
  for I := 0 to GetArrayLength(Lines) - 1 do
  begin
    if CompareText(Trim(Lines[I]), OldLine) = 0 then
    begin
      Lines[I] := NewLine;
      Changed := True;
    end;
  end;
  if Changed then
    SaveStringsToFile(FilePath, Lines, False);
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if CurStep = ssPostInstall then
  begin
    { Ensure existing ReShade.ini compiles ShutterSix_Optics.fx automatically on startup }
    PatchIniValue(ExpandConstant('{app}\ReShade.ini'), 'NoReloadOnInit=1', 'NoReloadOnInit=0');
    { Upgrade legacy default hidden telemetry bar to minimal so users see ShutterSix is live }
    PatchIniValue(ExpandConstant('{localappdata}\ShutterSix\ShutterSix.ini'), 'mode=hidden', 'mode=minimal');
  end;
end;

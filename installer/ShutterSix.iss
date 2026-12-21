#ifndef AppVersion
  #define AppVersion "0.1.0"
#endif

#define AppName "ShutterSix"
#define AppPublisher "ShutterSix (GPL-3.0 fork of PEVsufferer/ViceCam)"
#define AppURL "https://github.com/t12lve/ShutterSix"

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
WizardStyle=modern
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
Name: "ReShade"; Description: "ReShade 6.8+ Pipe & Optics Shader (ShutterSix_Pipe.addon64 + ShutterSix_Optics.fx)"; Types: full compact
Name: "StarterLUTs"; Description: "Starter .cube LUTs (5 calibrated 33-cube LUTs)"; Types: full compact
Name: "ShutterSixPLUS"; Description: "ShutterSixPLUS — 40 Curated GTA VI LUTs (Free Forever)"; Types: full

[Files]
; Core ASI (installed into mods\ for VODKA or plugins\ for VISE)
Source: "..\build\Release\ShutterSix.asi"; DestDir: "{code:GetAsiInstallDir}"; Components: Core; Flags: ignoreversion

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

[UninstallDelete]
Type: filesandordirs; Name: "{app}\ShutterSix_Docs"

[Code]
var
  ModePage: TWizardPage;
  RadioAuto: TNewRadioButton;
  RadioVodka: TNewRadioButton;
  RadioVise: TNewRadioButton;
  ReShadeWarnShown: Boolean;

function GetDefaultGameDir(Param: string): string;
var
  Candidates: array[0..8] of string;
  I: Integer;
begin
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
      Result := Candidates[I];
      Exit;
    end;
  end;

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

function DetectRuntimeMode(Dir: string): string;
begin
  if FileExists(AddBackslash(Dir) + 'vise_core.dll') or
     DirExists(AddBackslash(Dir) + 'plugins') then
    Result := 'VISE'
  else
    Result := 'VODKA';
end;

function GetSelectedRuntimeMode(): string;
begin
  if RadioVise.Checked then
    Result := 'VISE'
  else if RadioVodka.Checked then
    Result := 'VODKA'
  else
    Result := DetectRuntimeMode(WizardDirValue);
end;

function GetAsiInstallDir(Param: string): string;
begin
  if GetSelectedRuntimeMode() = 'VISE' then
    Result := AddBackslash(WizardDirValue) + 'plugins'
  else
    Result := AddBackslash(WizardDirValue) + 'mods';
end;

procedure InitializeWizard();
var
  NoteLabel: TNewStaticText;
begin
  ReShadeWarnShown := False;

  ModePage := CreateCustomPage(
    wpSelectDir,
    'Runtime Mode',
    'Choose how ShutterSix.asi should be installed in your game folder.'
  );

  RadioAuto := TNewRadioButton.Create(ModePage);
  RadioAuto.Parent := ModePage.Surface;
  RadioAuto.Caption := 'Auto-detect (Recommended) — uses plugins\ if VISE is present, otherwise mods\';
  RadioAuto.Left := 0;
  RadioAuto.Top := ScaleY(12);
  RadioAuto.Width := ModePage.SurfaceWidth;
  RadioAuto.Checked := True;

  RadioVodka := TNewRadioButton.Create(ModePage);
  RadioVodka.Parent := ModePage.Surface;
  RadioVodka.Caption := 'VODKA / Standalone ASI — install into <GameDir>\mods\';
  RadioVodka.Left := 0;
  RadioVodka.Top := ScaleY(44);
  RadioVodka.Width := ModePage.SurfaceWidth;

  RadioVise := TNewRadioButton.Create(ModePage);
  RadioVise.Parent := ModePage.Surface;
  RadioVise.Caption := 'VISE — install into <GameDir>\plugins\';
  RadioVise.Left := 0;
  RadioVise.Top := ScaleY(76);
  RadioVise.Width := ModePage.SurfaceWidth;

  NoteLabel := TNewStaticText.Create(ModePage);
  NoteLabel.Parent := ModePage.Surface;
  NoteLabel.AutoSize := False;
  NoteLabel.WordWrap := True;
  NoteLabel.Left := 0;
  NoteLabel.Top := ScaleY(118);
  NoteLabel.Width := ModePage.SurfaceWidth;
  NoteLabel.Height := ScaleY(60);
  NoteLabel.Caption :=
    'LUT packs are stored locally in %LOCALAPPDATA%\ShutterSix\luts\ ' +
    'so your game directory stays clean. Zero telemetry. Zero network calls.';
end;

function NextButtonClick(CurPageID: Integer): Boolean;
begin
  Result := True;

  if (CurPageID = wpSelectComponents) and
     WizardIsComponentSelected('ReShade') and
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
end;

function UpdateReadyMemo(Space, NewLine, MemoUserInfoInfo, MemoDirInfo,
  MemoTypeInfo, MemoComponentsInfo, MemoGroupInfo, MemoTasksInfo: string): string;
var
  ModeText: string;
begin
  if RadioAuto.Checked then
    ModeText := 'Auto-detect (' + GetSelectedRuntimeMode() + ' -> ' + GetAsiInstallDir('') + ')'
  else
    ModeText := GetSelectedRuntimeMode() + ' (' + GetAsiInstallDir('') + ')';

  Result :=
    MemoDirInfo + NewLine + NewLine +
    'Runtime mode:' + NewLine + Space + ModeText + NewLine + NewLine +
    MemoTypeInfo + NewLine + NewLine +
    MemoComponentsInfo + NewLine + NewLine +
    'LUT storage:' + NewLine + Space + ExpandConstant('{localappdata}\ShutterSix\luts\');
end;

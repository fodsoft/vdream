; V.Dream installer. Build it from this folder with:
;   iscc /DAppVersion=2.0.0 vdream.iss
; Next to this file there must be one folder per architecture holding the build
; (the contents of <build>/bin after `cmake --build`):
;   vdream-win-x64\   vdream-win-arm64\   vdream-win-x86\
; Only the folders that exist are packed; the installer picks the one that fits the PC.
; Result: vdream-<version>-windows.exe

#ifndef AppVersion
#  define AppVersion "2.0.0"
#endif

[Setup]
AppId={{8D3A5E52-6C1B-4F0A-9B7E-2F4C1A9D7E10}
AppName=V.Dream
AppVersion={#AppVersion}
AppVerName=V.Dream {#AppVersion}
AppPublisher=FODSOFT™
AppPublisherURL=https://fodsoft.com
AppSupportURL=https://github.com/fodsoft/vdream/issues
AppUpdatesURL=https://github.com/fodsoft/vdream/releases
VersionInfoVersion={#AppVersion}
SetupIconFile=vdream.ico
UninstallDisplayIcon={userappdata}\FODSOFT\V.Dream\icons\vdream_uninstaller.ico
UninstallDisplayName=V.Dream
DefaultDirName={localappdata}\FODSOFT\V.Dream\v{#AppVersion}
DefaultGroupName=V.Dream
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
ArchitecturesInstallIn64BitMode=x64compatible
OutputDir=.
OutputBaseFilename=vdream-{#AppVersion}-windows
WizardImageFile=vdream.bmp
WizardSmallImageFile=fodsoft.bmp
WizardStyle=modern
Compression=lzma2/max
SolidCompression=yes
UsePreviousAppDir=no
CloseApplications=yes
RestartApplications=no
LicenseFile=..\..\LICENSE
AppCopyright=© 2026 FODSOFT™. Néo Foderé de Frutos. All rights reserved.

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"
Name: "spanish"; MessagesFile: "compiler:Languages\Spanish.isl"
Name: "french"; MessagesFile: "compiler:Languages\French.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"

[Code]
function SetFileAttributes(lpFileName: string; dwFileAttributes: Integer): Boolean;
  external 'SetFileAttributesW@kernel32.dll stdcall';

function IsArm64(): Boolean;
begin
  Result := (ProcessorArchitecture = paArm64);
end;

function IsX64(): Boolean;
begin
  Result := (ProcessorArchitecture = paX64);
end;

function IsX86(): Boolean;
begin
  Result := (ProcessorArchitecture = paX86);
end;

procedure SetFolderIcon();
var
  iniPath: string;
  folderPath: string;
  iconPath: string;
begin
  folderPath := ExpandConstant('{localappdata}\FODSOFT\V.Dream');
  iniPath := folderPath + '\desktop.ini';
  iconPath := ExpandConstant('{userappdata}\FODSOFT\V.Dream\icons\vdream_folder.ico');
  SaveStringToFile(iniPath,
    '[.ShellClassInfo]'#13#10 +
    'IconResource=' + iconPath + ',0'#13#10,
    False);
  SetFileAttributes(folderPath, FILE_ATTRIBUTE_SYSTEM);
  SetFileAttributes(iniPath, FILE_ATTRIBUTE_HIDDEN or FILE_ATTRIBUTE_SYSTEM);
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if CurStep = ssPostInstall then
    SetFolderIcon();
end;

[Dirs]
Name: "{app}\roms"
Name: "{app}\bios"
Name: "{app}\saves"

[Files]
#if DirExists("vdream-win-x86")
Source: "vdream-win-x86\*"; DestDir: "{app}"; Flags: recursesubdirs createallsubdirs ignoreversion; Check: IsX86
#endif
#if DirExists("vdream-win-x64")
Source: "vdream-win-x64\*"; DestDir: "{app}"; Flags: recursesubdirs createallsubdirs ignoreversion; Check: IsX64
#endif
#if DirExists("vdream-win-arm64")
Source: "vdream-win-arm64\*"; DestDir: "{app}"; Flags: recursesubdirs createallsubdirs ignoreversion; Check: IsArm64
#endif
Source: "vdream_folder.ico"; DestDir: "{userappdata}\FODSOFT\V.Dream\icons"; Flags: ignoreversion
Source: "vdream_uninstaller.ico"; DestDir: "{userappdata}\FODSOFT\V.Dream\icons"; Flags: ignoreversion

[Icons]
Name: "{autodesktop}\V.Dream"; Filename: "{app}\vdream.exe"; Tasks: desktopicon
Name: "{group}\V.Dream"; Filename: "{app}\vdream.exe"
Name: "{group}\Update V.Dream"; Filename: "{app}\vdupdater.exe"
Name: "{group}\Uninstall V.Dream"; Filename: "{uninstallexe}"; IconFilename: "{userappdata}\FODSOFT\V.Dream\icons\vdream_uninstaller.ico"

[Run]
Filename: "{app}\vdream.exe"; Description: "{cm:LaunchProgram,V.Dream}"; Flags: nowait postinstall skipifsilent

[UninstallDelete]
Type: filesandordirs; Name: "{app}\*.old"

; Swizu Player Windows 安装包（Inno Setup 6）
; 含 MIDI 支持：ISCC installer\SwizuPlayer.iss
; 无 MIDI 支持：ISCC /DNoMIDI installer\SwizuPlayer.iss

#define MyAppVersion "0.1.1"
#define MyAppPublisher "qwerty-a11y"
#define MyAppURL "https://github.com/qwerty-a11y/SwizuPlayer"
#define MyAppExeName "appSwizuPlayer.exe"
#define MyProjectDir ".."
#define MyBuildDir "..\cmake-build-release"

#ifndef NoMIDI
#define MyAppName "Swizu Player"
#define MyVariant "MIDI"
#define MyEdition "含 MIDI 支持"
#else
#define MyAppName "Swizu Player No MIDI"
#define MyVariant "NoMIDI"
#define MyEdition "无 MIDI 支持"
#endif

[Setup]
#ifndef NoMIDI
AppId={{5E71A3D0-1B9C-4E62-8F6A-0C4D7B2D9F11}
#else
AppId={{8C2B7D4E-3F61-4A95-B0E7-6D1C9A2F5E84}
#endif
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppVerName={#MyAppName} {#MyAppVersion}
AppPublisher={#MyAppPublisher}
AppPublisherURL={#MyAppURL}
AppSupportURL={#MyAppURL}
AppUpdatesURL={#MyAppURL}
DefaultDirName={autopf}\{#MyAppName}
DefaultGroupName={#MyAppName}
DisableProgramGroupPage=yes
PrivilegesRequired=admin
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputDir={#MyProjectDir}\dist
OutputBaseFilename=SwizuPlayer-Setup-{#MyAppVersion}-{#MyVariant}
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
LicenseFile={#MyProjectDir}\LICENSE
UninstallDisplayIcon={app}\{#MyAppExeName}
VersionInfoVersion=0.1.1.0
VersionInfoProductVersion=0.1.1
VersionInfoProductName={#MyAppName}
VersionInfoCompany={#MyAppPublisher}
VersionInfoDescription={#MyAppName} {#MyAppVersion} 安装程序（{#MyEdition}）

[Languages]
Name: "chinesesimplified"; MessagesFile: "compiler:Languages\ChineseSimplified.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
Source: "{#MyBuildDir}\appSwizuPlayer.exe"; DestDir: "{app}"; Flags: ignoreversion
#ifndef NoMIDI
Source: "{#MyBuildDir}\*.dll"; DestDir: "{app}"; Flags: ignoreversion
#else
; 无 MIDI 版只排除 MIDI 私有运行库，主程序不直接依赖它们
Source: "{#MyBuildDir}\*.dll"; DestDir: "{app}"; Excludes: "libfluidsynth-3.dll,sndfile.dll"; Flags: ignoreversion
#endif
Source: "{#MyBuildDir}\qt.conf"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#MyBuildDir}\platforms\*"; DestDir: "{app}\platforms"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#MyBuildDir}\generic\*"; DestDir: "{app}\generic"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#MyBuildDir}\iconengines\*"; DestDir: "{app}\iconengines"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#MyBuildDir}\imageformats\*"; DestDir: "{app}\imageformats"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#MyBuildDir}\networkinformation\*"; DestDir: "{app}\networkinformation"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#MyBuildDir}\sqldrivers\*"; DestDir: "{app}\sqldrivers"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#MyBuildDir}\tls\*"; DestDir: "{app}\tls"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#MyBuildDir}\qml\*"; DestDir: "{app}\qml"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#MyBuildDir}\formatplugins\ffmpeg\*"; DestDir: "{app}\formatplugins\ffmpeg"; Flags: ignoreversion recursesubdirs createallsubdirs
#ifndef NoMIDI
Source: "{#MyBuildDir}\formatplugins\midi\*"; DestDir: "{app}\formatplugins\midi"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#MyBuildDir}\soundfonts\*"; DestDir: "{app}\soundfonts"; Flags: ignoreversion recursesubdirs createallsubdirs
#endif
Source: "{#MyProjectDir}\LICENSE"; DestDir: "{app}"; DestName: "LICENSE.txt"; Flags: ignoreversion
Source: "{#MyProjectDir}\vendor\chromaprint\LICENSE.md"; DestDir: "{app}\licenses"; DestName: "chromaprint-LICENSE.md"; Flags: ignoreversion

[Icons]
Name: "{autoprograms}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"
Name: "{autodesktop}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"; Tasks: desktopicon

[Run]
Filename: "{app}\{#MyAppExeName}"; Description: "启动 {#MyAppName}"; Flags: nowait postinstall skipifsilent

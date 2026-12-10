; SPDX-License-Identifier: GPL-3.0-or-later
[Setup]
AppId=io.github.yasuyuki-baba.Synth1X
AppName=Synth1X
AppPublisher=babab
AppPublisherURL=https://github.com/yasuyuki-baba/synth1x
AppVersion={#ProductVersion}
VersionInfoVersion={#FileVersion}
DefaultDirName={autopf}\Synth1X
DisableProgramGroupPage=yes
ArchitecturesAllowed=x64os
ArchitecturesInstallIn64BitMode=x64os
PrivilegesRequired=admin
OutputDir={#PackageDir}
OutputBaseFilename=Synth1X-windows-setup
LicenseFile={#PayloadDir}\LICENSE
WizardStyle=modern

[Types]
Name: "full"; Description: "All components"
Name: "custom"; Description: "Custom installation"; Flags: iscustom

[Components]
Name: "standalone"; Description: "Standalone application"; Types: full custom
Name: "vst3"; Description: "VST3 plug-in"; Types: full custom
Name: "clap"; Description: "CLAP plug-in"; Types: full custom

[Files]
Source: "{#PayloadDir}\Synth1X.exe"; DestDir: "{app}"; Components: standalone; Flags: ignoreversion
Source: "{#PayloadDir}\Synth1X.vst3\*"; DestDir: "{commoncf}\VST3\Synth1X.vst3"; Components: vst3; Flags: ignoreversion recursesubdirs
Source: "{#PayloadDir}\Synth1X.clap"; DestDir: "{commoncf}\CLAP"; Components: clap; Flags: ignoreversion
Source: "{#PayloadDir}\LICENSE"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#PayloadDir}\README.txt"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#PayloadDir}\INSTALL.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#PayloadDir}\MIGRATION.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#PayloadDir}\migrate-synth2.ps1"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#PayloadDir}\dependencies.json"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#PayloadDir}\notices\*"; DestDir: "{app}\notices"; Flags: ignoreversion recursesubdirs

[Icons]
Name: "{commonprograms}\Synth1X"; Filename: "{app}\Synth1X.exe"; Components: standalone

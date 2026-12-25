#ifndef MyAppVersion
  #define MyAppVersion "0.1.2"
#endif

[Setup]
AppId={{8F94C21D-5B17-4A8E-9D63-1B52A08255A1}
AppName=DOSBox ISA Lab
AppVersion={#MyAppVersion}
AppPublisher=DOSBox ISA Lab
DefaultDirName={autopf}\DOSBox ISA Lab
DefaultGroupName=DOSBox ISA Lab
DisableProgramGroupPage=yes
PrivilegesRequired=admin
PrivilegesRequiredOverridesAllowed=dialog
OutputDir=..\
OutputBaseFilename=isalab-setup-windows
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
ChangesEnvironment=yes

[Languages]
Name: "spanish"; MessagesFile: "compiler:Languages\Spanish.isl"
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "addpath"; Description: "Añadir el comando 'isalab' al PATH (para ejecutar desde consola)"; Flags: checkedonce
Name: "desktopicon"; Description: "Crear acceso directo en el Escritorio"; Flags: checkedonce
Name: "proteus"; Description: "Instalar componente DOSBOX_8255_DB25 en Proteus 8 automáticamente"; Flags: checkedonce

[Files]
Source: "..\pkg\dosbox-isa-lab-windows\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{group}\DOSBox ISA Lab"; Filename: "{app}\isalab.bat"; WorkingDir: "{app}"
Name: "{group}\DOSBox ISA Lab Options"; Filename: "{app}\isalab_options.bat"; WorkingDir: "{app}"
Name: "{group}\Instalar componente en Proteus 8"; Filename: "{app}\proteus\instalar_proteus.bat"; WorkingDir: "{app}\proteus"
Name: "{group}\Desinstalar DOSBox ISA Lab"; Filename: "{uninstallexe}"
Name: "{autodesktop}\DOSBox ISA Lab"; Filename: "{app}\isalab.bat"; WorkingDir: "{app}"; Tasks: desktopicon

[Registry]
Root: HKCU; Subkey: "Environment"; ValueType: expandsz; ValueName: "Path"; ValueData: "{olddata};{app}"; Tasks: addpath; Check: NeedsAddPath(ExpandConstant('{app}'))

[Run]
Filename: "{app}\proteus\instalar_proteus.bat"; Parameters: "/silent"; Flags: runhidden; Tasks: proteus; StatusMsg: "Instalando librerías para Proteus 8..."

[Code]
function NeedsAddPath(Param: string): boolean;
var
  OrigPath: string;
begin
  if not RegQueryStringValue(HKEY_CURRENT_USER, 'Environment', 'Path', OrigPath) then
  begin
    Result := True;
    exit;
  end;
  Result := Pos(';' + Uppercase(Param) + ';', ';' + Uppercase(OrigPath) + ';') = 0;
end;

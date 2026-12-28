#define ProductName "LYwintabs"
#define PackageVersion "0.1.0-preview.57"
#define PluginName "LYwintabs.Explorer.dll"
#define LauncherName "LYwintabs.Launcher.exe"
#define HandoffName "LYwintabs.Handoff.exe"
#define TransferPath "Transfer\LYwintabs.Transfer.exe"
#define PayloadPath "{app}\" + BuildTag
#define PluginHash GetSHA256OfFile(PluginDll)
#define LauncherHash GetSHA256OfFile(LauncherExe)
#define TransferHash GetSHA256OfFile(TransferDir + "\LYwintabs.Transfer.exe")
#define LegacyClassId "{4A917ED1-591A-4EB4-AFF4-262CDCAB2152}"
#define PreviousLayoutClassId "{FB715715-57EA-4CE3-AC04-3E2C14B099BF}"
#define PreviousSettingsClassId "{EC31D207-DA99-4916-BED9-BEC162D4B56F}"
#define PreviousAutoAttachClassId "{8F6DA47F-2391-4BBA-BBA1-746EACC4490D}"
#define PreviousToolbarClassId "{D22BB869-3DF2-44DC-A611-CE723699C654}"
#define PreviousBookmarkClassId "{05748C5D-BD1D-48E9-BD02-E0E813DCBBBD}"
#define PreviousBookmarkDragClassId "{AD1DB7CE-F07D-4454-9BEE-942F1F4B9721}"
#define PreviousBookmarkEditClassId "{43F93CCE-6AEE-440B-BBA0-2EBAF6D6A483}"
#define PreviousBookmarkStyleClassId "{A8E78474-6548-4A5E-90B9-88F1B3EE79AE}"
#define PreviousAdaptiveTabsClassId "{39C4ABA3-848E-4C04-B820-B823C7FA3965}"
#define PreviousBrowserUiClassId "{D1FBC879-9A83-4D9F-957F-30E19FB22C4F}"
#define PreviousLucideIconsClassId "{E3EE511E-6945-4FEE-B8C5-59CCF27BBAF5}"
#define PreviousUnifiedCaptionClassId "{7FCCD37B-856B-4F7E-BFC2-4B576D7B5845}"
#define PreviousPluginThemeClassId "{E8A264B0-F03D-4E6A-80AB-065109BD6A00}"
#define PreviousWindowsThemeClassId "{E9EC36F3-BBDB-4C53-9DCA-C6272974484A}"
#define PreviousLanTransferClassId "{A063976E-0AA6-44C1-8F23-5CC6E234C22D}"
#define PreviousDirectoryClassId "{2CFDF0B9-EFBB-423D-9788-D64D8C975A18}"
#define PreviousMacStyleClassId "{7B26EEF3-CAE7-415B-82B8-7C057486EA1D}"
#define PreviousPaintFixClassId "{3986B961-77E7-4AD2-AC03-F8355ADB5037}"
#define PreviousBackgroundTransferClassId "{1C7AF264-1765-4C30-87A5-B529D0CF7A36}"
#define PreviousTransferPopupClassId "{C980E45A-0E68-42E9-A07F-4FDF0B0CD70D}"
#define PreviousForegroundClassId "{7F163C25-1177-4B55-996E-3D066B0FE911}"
#define ClassId "{B5ABC93E-9B6E-4A71-8AAA-2DE01C5A918B}"
#define ClassKey "Software\Classes\CLSID\" + ClassId
#define LiteralClassId "{" + ClassId
#define LiteralClassKey "Software\Classes\CLSID\" + LiteralClassId
#define CommandKey "Software\Classes\Directory\Background\shell\LYwintabs.FavoritesBar"
#define StartupKey "Software\Microsoft\Windows\CurrentVersion\Run"
#define StartupName "LYwintabs"
#define StartupConfigured "StartupConfigured"
#define ShortcutName "LYwintabs 文件资源管理器"

[Setup]
SetupMutex=Local\LYwintabs.Setup
AppId={code:InstallAppId}
AppName={#ProductName}
AppVersion={#PackageVersion}
VersionInfoVersion=0.1.0.57
VersionInfoProductTextVersion={#PackageVersion}
LicenseFile=..\EULA.txt
DefaultDirName={autopf64}\LYwintabs
UninstallDisplayName=LYwintabs Explorer Extension
UninstallDisplayIcon={#PayloadPath}\{#LauncherName}
SetupIconFile=..\app\LYwintabs.ico
OutputBaseFilename=LYwintabs-Win10-x64-{#PackageVersion}-Setup
ArchitecturesAllowed=x64compatible and not arm64
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.17763
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
UsePreviousPrivileges=no
UsePreviousAppDir=no
UsePreviousLanguage=no
DisableDirPage=no
DisableProgramGroupPage=yes
ChangesAssociations=yes
SetupLogging=yes
CloseApplications=no
RestartApplications=no
WizardStyle=modern

[Messages]
PrivilegesRequiredOverrideTitle=选择安装范围
PrivilegesRequiredOverrideInstruction=谁可以使用 LYwintabs？
PrivilegesRequiredOverrideText1=%1 可以为所有用户安装（需要管理员权限），也可以仅为当前用户安装。
PrivilegesRequiredOverrideText2=%1 可以仅为当前用户安装，也可以为所有用户安装（需要管理员权限）。
PrivilegesRequiredOverrideAllUsers=为所有用户安装(&A)
PrivilegesRequiredOverrideAllUsersRecommended=为所有用户安装（推荐）(&A)
PrivilegesRequiredOverrideCurrentUser=仅为我安装(&M)
PrivilegesRequiredOverrideCurrentUserRecommended=仅为我安装（推荐）(&M)
WizardLicense=最终用户许可协议（EULA）
LicenseLabel3=请阅读以下许可协议。选择「我同意此协议」后可继续安装。
LicenseAccepted=我同意此协议(&A)
LicenseNotAccepted=我不同意此协议(&D)

[Files]
Source: "{#LauncherExe}"; DestName: "{#HandoffName}"; Flags: dontcopy
Source: "{#PluginDll}"; DestDir: "{#PayloadPath}"; DestName: "{#PluginName}"; Flags: ignoreversion uninsrestartdelete; Check: NeedsInstalledFileCopy('{#PluginName}', '{#PluginHash}')
Source: "{#LauncherExe}"; DestDir: "{#PayloadPath}"; DestName: "{#LauncherName}"; Flags: ignoreversion uninsrestartdelete; Check: NeedsInstalledFileCopy('{#LauncherName}', '{#LauncherHash}')
Source: "{#TransferDir}\*"; DestDir: "{#PayloadPath}\Transfer"; Excludes: "*.pdb,diagnostics-endpoint.json"; Flags: ignoreversion recursesubdirs; Check: not IsAdminInstallMode
Source: "{#TransferDir}\*"; DestDir: "{#PayloadPath}\Transfer"; Excludes: "*.pdb,diagnostics-endpoint.json"; Flags: ignoreversion recursesubdirs restartreplace uninsrestartdelete; Check: IsAdminInstallMode
#ifdef DiagnosticsConfig
Source: "{#DiagnosticsConfig}"; DestDir: "{#PayloadPath}\Transfer"; DestName: "diagnostics-endpoint.json"; Flags: ignoreversion
#endif
Source: "..\EULA.txt"; DestDir: "{#PayloadPath}"; Flags: ignoreversion
Source: "..\LICENSE"; DestDir: "{#PayloadPath}"; Flags: ignoreversion
Source: "..\THIRD-PARTY-NOTICES.md"; DestDir: "{#PayloadPath}"; Flags: ignoreversion
Source: "assets\Lucide-ISC.txt"; DestDir: "{#PayloadPath}\Licenses"
Source: "assets\Feather-MIT.txt"; DestDir: "{#PayloadPath}\Licenses"
Source: "assets\Fluent-UI-System-Icons-MIT.txt"; DestDir: "{#PayloadPath}\Licenses"
Source: "assets\Inno-Setup-License.txt"; DestDir: "{#PayloadPath}\Licenses"

[Registry]
Root: HKA; Subkey: "{#LiteralClassKey}"; ValueType: string; ValueData: "LYwintabs Explorer Favorites Bar"
Root: HKA; Subkey: "{#LiteralClassKey}\InprocServer32"; ValueType: string; ValueData: "{#PayloadPath}\{#PluginName}"
Root: HKA; Subkey: "{#LiteralClassKey}\InprocServer32"; ValueType: string; ValueName: "ThreadingModel"; ValueData: "Apartment"
Root: HKA; Subkey: "{#CommandKey}"; ValueType: string; ValueData: "LYwintabs 收藏栏"
Root: HKA; Subkey: "{#CommandKey}"; ValueType: string; ValueName: "ExplorerCommandHandler"; ValueData: "{#LiteralClassId}"

[Run]
Filename: "{#PayloadPath}\{#LauncherName}"; Parameters: "{code:LaunchParameters|start}"; Flags: nowait runasoriginaluser; BeforeInstall: FinishPrivateUpgrade

[Icons]
Name: "{autoprograms}\{#ShortcutName}"; Filename: "{#PayloadPath}\{#LauncherName}"; Parameters: "{code:LaunchParameters|open}"; Comment: "打开已启用 LYwintabs 的资源管理器"; Flags: uninsneveruninstall
Name: "{autodesktop}\{#ShortcutName}"; Filename: "{#PayloadPath}\{#LauncherName}"; Parameters: "{code:LaunchParameters|open}"; Comment: "打开已启用 LYwintabs 的资源管理器"; Flags: uninsneveruninstall

[Code]
var
  StartupBeforeUpgrade: String;
  PreserveStartupOptOut: Boolean;
  PreviousPayload: String;
  AttachBlocked: Boolean;
  UpgradeBlocked, ResumeWatcher: Boolean;

function DirectoryAttributes(const Path: String): LongWord;
  external 'GetFileAttributesW@kernel32.dll stdcall';

function LaunchParameters(Param: String): String;
begin
  if IsAdminInstallMode then
    Result := '--machine-' + Param
  else if Param = 'open' then
    Result := '--open'
  else
    Result := '';
end;

function ShouldSkipPage(PageID: Integer): Boolean;
begin
  Result := IsAdminInstallMode and (PageID = wpSelectDir);
end;

function InstallAppId(Param: String): String;
var
  Directory: String;
begin
  Result := '';
  if WizardForm = nil then
    Exit;
  Directory := WizardDirValue();
  if Directory <> '' then
    Result := 'LYwintabs.Explorer.x64.' + GetSHA256OfUnicodeString(UpperCase(AddBackslash(ExpandFileName(Directory))));
end;

function NeedsInstalledFileCopy(const FileName, Hash: String): Boolean;
var
  Target: String;
begin
  Target := AddBackslash(ExpandConstant('{#PayloadPath}')) + FileName;
  Result := True;
  if not FileExists(Target) then
    Exit;
  try
    Result := CompareText(GetSHA256OfFile(Target), Hash) <> 0;
    if not Result then
      Log('Reusing installed ' + FileName + ': SHA-256 matches ' + Hash + '.');
  except
    Log('Unable to read the SHA-256 of ' + FileName + ': ' + GetExceptionMessage);
  end;
end;

function StartupCommand(const Directory: String): String;
begin
  Result := '"' + AddBackslash(Directory) + '{#LauncherName}"';
  if IsAdminInstallMode then
    Result := Result + ' --machine-start';
end;

function StartupPointsToKnownClass(const Command, ClassId: String): Boolean;
var
  Dll: String;
  Directory: String;
begin
  Result := False;
  if not RegQueryStringValue(HKA, 'Software\Classes\CLSID\' + ClassId + '\InprocServer32', '', Dll) then
    Exit;
  Directory := ExtractFileDir(Dll);
  Result := (CompareText(ExtractFileName(Dll), '{#PluginName}') = 0)
    and (Directory <> '') and (CompareText(ExpandFileName(Dll), Dll) = 0)
    and (CompareText(Command, StartupCommand(Directory)) = 0);
end;


function CurrentProcessId(): Cardinal;
  external 'GetCurrentProcessId@kernel32.dll stdcall';
function ProcessIdToSessionId(ProcessId: Cardinal; var SessionId: Cardinal): Integer;
  external 'ProcessIdToSessionId@kernel32.dll stdcall';
function DesktopShellWindow(): NativeInt;
  external 'GetShellWindow@user32.dll stdcall';
function WindowProcessId(Window: NativeInt; var ProcessId: Cardinal): Cardinal;
  external 'GetWindowThreadProcessId@user32.dll stdcall';
function OpenDesktopProcess(Access: Cardinal; InheritHandle: Integer; ProcessId: Cardinal): NativeInt;
  external 'OpenProcess@kernel32.dll stdcall';
function OpenDesktopToken(Process: NativeInt; Access: Cardinal; var Token: NativeInt): Integer;
  external 'OpenProcessToken@advapi32.dll stdcall';
function QueryTokenUser(Token: NativeInt; InfoClass: Integer; Buffer: NativeInt; Bytes: Cardinal;
  var RequiredBytes: Cardinal): Integer;
  external 'GetTokenInformation@advapi32.dll stdcall';
function ReadLocalPointer(Process, Address: NativeInt; var Value: NativeInt; Bytes: NativeInt;
  var BytesRead: NativeInt): Integer;
  external 'ReadProcessMemory@kernel32.dll stdcall';
function CloseDesktopHandle(Handle: NativeInt): Integer;
  external 'CloseHandle@kernel32.dll stdcall';
function SidToString(Sid: NativeInt; var Text: NativeInt): Integer;
  external 'ConvertSidToStringSidW@advapi32.dll stdcall';
function WideStringLength(Text: NativeInt): Integer;
  external 'lstrlenW@kernel32.dll stdcall';
function CopyWideString(Dest: String; Source: NativeInt; Count: Integer): NativeInt;
  external 'lstrcpynW@kernel32.dll stdcall';
function AllocateLocal(Flags: Cardinal; Bytes: NativeInt): NativeInt;
  external 'LocalAlloc@kernel32.dll stdcall';
function FreeLocal(Buffer: NativeInt): NativeInt;
  external 'LocalFree@kernel32.dll stdcall';

function TokenUserSid(Token: NativeInt): String;
var
  Buffer, Sid, Text, BytesRead: NativeInt;
  Bytes, Written: Cardinal;
  Chars: Integer;
  Value: String;
begin
  Result := '';
  Bytes := 0;
  QueryTokenUser(Token, 1, 0, 0, Bytes); { TokenUser }
  if (Bytes = 0) or (Bytes > 1024) then Exit;
  Buffer := AllocateLocal(0, Bytes);
  if Buffer = 0 then Exit;
  try
    if QueryTokenUser(Token, 1, Buffer, Bytes, Written) = 0 then Exit;
    // The first field of TOKEN_USER is a native PSID. -1 denotes this process.
    if (Written < SizeOf(Sid)) or
      (ReadLocalPointer(-1, Buffer, Sid, SizeOf(Sid), BytesRead) = 0) or
      (BytesRead <> SizeOf(Sid)) or (Sid = 0) or (SidToString(Sid, Text) = 0) then Exit;
    try
      Chars := WideStringLength(Text);
      if (Chars < 5) or (Chars > 184) then Exit;
      SetLength(Value, Chars + 1);
      if CopyWideString(Value, Text, Chars + 1) <> 0 then begin
        SetLength(Value, Chars);
        Result := Value;
      end;
    finally
      FreeLocal(Text);
    end;
  finally
    FreeLocal(Buffer);
  end;
end;

function SessionUserSid(): String;
var
  SessionId, ShellSession, ShellPid, ConfirmedPid: Cardinal;
  ShellWindow, ShellProcess, Token: NativeInt;
begin
  Result := '';
  // Use the desktop shell's identity, which survives alternate UAC credentials
  // and does not depend on reaching a domain controller.
  if (ProcessIdToSessionId(CurrentProcessId(), SessionId) = 0) or (SessionId = 0) then Exit;
  ShellWindow := DesktopShellWindow();
  if (ShellWindow = 0) or (WindowProcessId(ShellWindow, ShellPid) = 0)
    or (ProcessIdToSessionId(ShellPid, ShellSession) = 0) or (ShellSession <> SessionId) then Exit;
  ShellProcess := OpenDesktopProcess($1000, 0, ShellPid); { PROCESS_QUERY_LIMITED_INFORMATION }
  if ShellProcess = 0 then Exit;
  try
    if OpenDesktopToken(ShellProcess, $0008, Token) = 0 then Exit; { TOKEN_QUERY }
    try
      if (DesktopShellWindow() <> ShellWindow) or (WindowProcessId(ShellWindow, ConfirmedPid) = 0)
        or (ConfirmedPid <> ShellPid) then Exit;
      Result := TokenUserSid(Token);
    finally
      CloseDesktopHandle(Token);
    end;
  finally
    CloseDesktopHandle(ShellProcess);
  end;
end;

function IsLocalInstalledFile(const Path, Name: String): Boolean;
begin
  Result := (Length(Path) > 3) and (Pos(UpperCase(Copy(Path, 1, 1)), 'ABCDEFGHIJKLMNOPQRSTUVWXYZ') > 0)
    and (Copy(Path, 2, 2) = ':\') and (CompareText(ExtractFileName(Path), Name) = 0)
    and (CompareText(ExpandFileName(Path), Path) = 0) and FileExists(Path);
end;

function HasPrivatePlugin(const ClassesKey: String): Boolean;
var
  Ids, ClassId, Dll: String;
  Separator: Integer;
begin
  Result := True;
  Ids := '{#ClassId}|' + '{#PreviousForegroundClassId}|' + '{#PreviousTransferPopupClassId}|' +
    '{#PreviousBackgroundTransferClassId}|' + '{#PreviousPaintFixClassId}|' + '{#PreviousMacStyleClassId}|' +
    '{#PreviousDirectoryClassId}|' + '{#PreviousLanTransferClassId}|' + '{#PreviousPluginThemeClassId}|' +
    '{#PreviousWindowsThemeClassId}|' + '{#PreviousUnifiedCaptionClassId}|' + '{#PreviousLucideIconsClassId}|' +
    '{#PreviousBrowserUiClassId}|' + '{#PreviousAdaptiveTabsClassId}|' + '{#PreviousBookmarkStyleClassId}|' +
    '{#PreviousBookmarkEditClassId}|' + '{#PreviousBookmarkDragClassId}|' + '{#PreviousBookmarkClassId}|' +
    '{#PreviousToolbarClassId}|' + '{#PreviousAutoAttachClassId}|' + '{#PreviousSettingsClassId}|' +
    '{#PreviousLayoutClassId}|' + '{#LegacyClassId}|';
  while Ids <> '' do begin
    Separator := Pos('|', Ids);
    ClassId := Copy(Ids, 1, Separator - 1);
    Delete(Ids, 1, Separator);
    if RegQueryStringValue(HKU, ClassesKey + '\CLSID\' + ClassId + '\InprocServer32', '', Dll)
      and IsLocalInstalledFile(Dll, '{#PluginName}') then Exit;
  end;
  Result := False;
end;

procedure RememberPrivateVersion(const Version: String; var Versions: String);
var
  I: Integer;
begin
  // Display only short version tokens. Never copy arbitrary user strings to the elevated dialog or log.
  if (Length(Version) < 1) or (Length(Version) > 40) or (Length(Versions) > 200) then Exit;
  if Pos(Copy(Version, 1, 1), '0123456789') = 0 then Exit;
  for I := 1 to Length(Version) do
    if Pos(Copy(Version, I, 1), '0123456789.-abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ') = 0 then Exit;
  if Pos(', ' + Version + ', ', ', ' + Versions + ', ') <> 0 then Exit;
  if Versions <> '' then Versions := Versions + ', ';
  Versions := Versions + Version;
end;

function HasPrivateUninstaller(const UserSid: String; Root: Integer; var Versions: String): Boolean;
var
  AppIdPrefix, Key, Entry, Name, Command, FileName, Version: String;
  Entries: TArrayOfString;
  I, ClosingQuote: Integer;
begin
  Result := False;
  AppIdPrefix := 'LYwintabs.Explorer.x64.';
  Key := UserSid + '\Software\Microsoft\Windows\CurrentVersion\Uninstall';
  if not RegGetSubkeyNames(Root, Key, Entries) then Exit;
  for I := 0 to GetArrayLength(Entries) - 1 do begin
    Entry := Key + '\' + Entries[I];
    if ((CompareText(Entries[I], 'LYwintabs.Explorer.x64_is1') <> 0)
      and (CompareText(Copy(Entries[I], 1, Length(AppIdPrefix)), AppIdPrefix) <> 0))
      or not RegQueryStringValue(Root, Entry, 'DisplayName', Name)
      or (CompareText(Name, 'LYwintabs Explorer Extension') <> 0)
      or not RegQueryStringValue(Root, Entry, 'UninstallString', Command) then Continue;
    // Inspect the Inno pair only; never run a command obtained from a user hive.
    if Copy(Command, 1, 1) = '"' then begin
      Delete(Command, 1, 1);
      ClosingQuote := Pos('"', Command);
      if ClosingQuote = 0 then Continue;
      Command := Copy(Command, 1, ClosingQuote - 1);
    end;
    FileName := ExtractFileName(Command);
    if (CompareText(Copy(FileName, 1, 5), 'unins') = 0)
      and (CompareText(ExtractFileExt(FileName), '.exe') = 0)
      and IsLocalInstalledFile(Command, FileName) and FileExists(ChangeFileExt(Command, '.dat')) then begin
      Result := True;
      if RegQueryStringValue(Root, Entry, 'DisplayVersion', Version) then
        RememberPrivateVersion(Version, Versions);
    end;
  end;
end;

function MachineInstallScopeError(): String;
var
  Sid, Versions: String;
  HasUninstaller: Boolean;
  UserKeys: TArrayOfString;
begin
  Result := '';
  if not IsAdminInstallMode then Exit;
  Sid := SessionUserSid();
  if (Sid = '') or not RegGetSubkeyNames(HKU, Sid, UserKeys) then begin
    Result := '无法确认此桌面会话的用户安装状态。请从要使用 LYwintabs 的账户桌面重新运行安装程序。'#13#10
      'Setup could not verify the desktop user''s installation. Run Setup again from that user''s desktop.';
    Exit;
  end;
  Versions := '';
  HasUninstaller := HasPrivateUninstaller(Sid, HKU64, Versions);
  if HasPrivateUninstaller(Sid, HKU32, Versions) then HasUninstaller := True;
  if HasUninstaller or HasPrivatePlugin(Sid + '_Classes') or HasPrivatePlugin(Sid + '\Software\Classes') then begin
    Result := '已检测到 LYwintabs 当前用户版';
    if Versions <> '' then Result := Result + ' (' + Versions + ')';
    Result := Result + '。'#13#10#13#10
      '请先在 Windows 设置的「应用」中卸载“仅为我安装”的版本，再重新运行安装程序并选择“为所有用户安装”。'#13#10
      '已有的全用户版可以保留。安装程序不会自动卸载。'#13#10#13#10
      'Uninstall the per-user version(s) from Apps in Windows Settings, then run Setup again and choose "Install for all users". Keep the existing all-users installation. Nothing will be removed automatically.';
  end;
end;

function InitializeSetup(): Boolean;
var
  Handler: String;
  Command: String;
  Dll: String;
  ScopeError: String;
begin
  ScopeError := MachineInstallScopeError();
  if ScopeError <> '' then begin
    Log(ScopeError);
    if not WizardSilent then MsgBox(ScopeError, mbError, MB_OK);
    Result := False;
    Exit;
  end;
  Result := True;
  if RegKeyExists(HKA, '{#CommandKey}') then begin
    Result := RegQueryStringValue(HKA, '{#CommandKey}', 'ExplorerCommandHandler', Handler)
      and ((CompareText(Handler, '{#ClassId}') = 0)
        or (CompareText(Handler, '{#PreviousForegroundClassId}') = 0)
        or (CompareText(Handler, '{#PreviousTransferPopupClassId}') = 0)
        or (CompareText(Handler, '{#PreviousBackgroundTransferClassId}') = 0)
        or (CompareText(Handler, '{#PreviousPaintFixClassId}') = 0)
        or (CompareText(Handler, '{#PreviousMacStyleClassId}') = 0)
        or (CompareText(Handler, '{#PreviousDirectoryClassId}') = 0)
        or (CompareText(Handler, '{#PreviousLanTransferClassId}') = 0)
        or (CompareText(Handler, '{#PreviousPluginThemeClassId}') = 0)
        or (CompareText(Handler, '{#PreviousWindowsThemeClassId}') = 0)
        or (CompareText(Handler, '{#PreviousUnifiedCaptionClassId}') = 0)
        or (CompareText(Handler, '{#PreviousLucideIconsClassId}') = 0)
        or (CompareText(Handler, '{#PreviousBrowserUiClassId}') = 0)
        or (CompareText(Handler, '{#PreviousAdaptiveTabsClassId}') = 0)
        or (CompareText(Handler, '{#PreviousBookmarkStyleClassId}') = 0)
        or (CompareText(Handler, '{#PreviousBookmarkEditClassId}') = 0)
        or (CompareText(Handler, '{#PreviousBookmarkDragClassId}') = 0)
        or (CompareText(Handler, '{#PreviousBookmarkClassId}') = 0)
        or (CompareText(Handler, '{#PreviousToolbarClassId}') = 0)
        or (CompareText(Handler, '{#PreviousAutoAttachClassId}') = 0)
        or (CompareText(Handler, '{#PreviousSettingsClassId}') = 0)
        or (CompareText(Handler, '{#PreviousLayoutClassId}') = 0)
        or (CompareText(Handler, '{#LegacyClassId}') = 0));
  end;
  if not Result then begin
    MsgBox('The Explorer command belongs to a different extension.', mbError, MB_OK);
    Exit;
  end;
  // The shared Run value serves every user. Its opt-out is stored per user by the launcher settings.
  // A missing private Run value only represents an opt-out once registration has succeeded.
  PreserveStartupOptOut := not IsAdminInstallMode and (Handler <> '') and RegValueExists(HKA,
    'Software\Classes\CLSID\' + Handler, '{#StartupConfigured}');
  if (Handler <> '')
    and RegQueryStringValue(HKA, 'Software\Classes\CLSID\' + Handler + '\InprocServer32', '', Dll)
    and (CompareText(ExtractFileName(Dll), '{#PluginName}') = 0)
    and (CompareText(ExpandFileName(Dll), Dll) = 0)
    and FileExists(Dll) then
    PreviousPayload := ExtractFileDir(Dll);
  if RegQueryStringValue(HKA, '{#StartupKey}', '{#StartupName}', Command)
    and (StartupPointsToKnownClass(Command, '{#ClassId}')
      or StartupPointsToKnownClass(Command, '{#PreviousForegroundClassId}')
      or StartupPointsToKnownClass(Command, '{#PreviousTransferPopupClassId}')
      or StartupPointsToKnownClass(Command, '{#PreviousBackgroundTransferClassId}')
      or StartupPointsToKnownClass(Command, '{#PreviousPaintFixClassId}')
      or StartupPointsToKnownClass(Command, '{#PreviousMacStyleClassId}')
      or StartupPointsToKnownClass(Command, '{#PreviousDirectoryClassId}')
      or StartupPointsToKnownClass(Command, '{#PreviousLanTransferClassId}')
      or StartupPointsToKnownClass(Command, '{#PreviousPluginThemeClassId}')
      or StartupPointsToKnownClass(Command, '{#PreviousWindowsThemeClassId}')
      or StartupPointsToKnownClass(Command, '{#PreviousUnifiedCaptionClassId}')
      or StartupPointsToKnownClass(Command, '{#PreviousLucideIconsClassId}')
      or StartupPointsToKnownClass(Command, '{#PreviousBrowserUiClassId}')
      or StartupPointsToKnownClass(Command, '{#PreviousAdaptiveTabsClassId}')
      or StartupPointsToKnownClass(Command, '{#PreviousBookmarkStyleClassId}')
      or StartupPointsToKnownClass(Command, '{#PreviousBookmarkEditClassId}')
      or StartupPointsToKnownClass(Command, '{#PreviousBookmarkDragClassId}')
      or StartupPointsToKnownClass(Command, '{#PreviousBookmarkClassId}')
      or StartupPointsToKnownClass(Command, '{#PreviousToolbarClassId}')
      or StartupPointsToKnownClass(Command, '{#PreviousAutoAttachClassId}')
      or StartupPointsToKnownClass(Command, '{#PreviousSettingsClassId}')
      or StartupPointsToKnownClass(Command, '{#PreviousLayoutClassId}')
      or StartupPointsToKnownClass(Command, '{#LegacyClassId}')) then
    StartupBeforeUpgrade := Command;
end;

function CloseTransferAt(const TransferExe, ExpectedHash: String): Boolean;
var
  ExitCode: Integer;
begin
  Result := True;
  if not FileExists(TransferExe) then
    Exit;
  try
    if (ExpectedHash <> '') and (CompareText(GetSHA256OfFile(TransferExe), ExpectedHash) <> 0) then
      Exit;
  except
    Log('Unable to verify the installed LAN transfer executable: ' + GetExceptionMessage);
    Result := False;
    Exit;
  end;
  ExitCode := 0;
  Result := Exec(TransferExe, '--close-if-idle', '', SW_HIDE, ewWaitUntilTerminated, ExitCode)
    and (ExitCode = 0);
  if not Result then
    Log('Unable to close this installation''s LAN transfer panel. Code: ' + IntToStr(ExitCode));
end;

function CloseTransferPanel(): Boolean;
begin
  Result := CloseTransferAt(ExpandConstant('{#PayloadPath}\{#TransferPath}'), '{#TransferHash}');
end;

function PrivateRegistrationMatches(const Payload: String): Boolean;
var
  Handler, Dll: String;
begin
  Result := RegQueryStringValue(HKCU, '{#CommandKey}', 'ExplorerCommandHandler', Handler)
    and (CompareText(Handler, '{#ClassId}') = 0)
    and RegQueryStringValue(HKCU, '{#ClassKey}\InprocServer32', '', Dll)
    and (CompareText(Dll, AddBackslash(Payload) + '{#PluginName}') = 0);
end;

function ReleaseUpgradeBlock(): Boolean;
var
  Pending: Cardinal;
begin
  Result := not UpgradeBlocked;
  if Result then Exit;
  // Value 1 belongs to uninstall. Never clear another operation's barrier.
  Result := not RegValueExists(HKCU, '{#ClassKey}', 'UninstallPending')
    or (RegQueryDWordValue(HKCU, '{#ClassKey}', 'UninstallPending', Pending)
      and (Pending = 2) and RegDeleteValue(HKCU, '{#ClassKey}', 'UninstallPending'));
  if Result then UpgradeBlocked := False;
end;

procedure FinishPrivateUpgrade();
begin
  if IsAdminInstallMode then Exit;
  if not PrivateRegistrationMatches(ExpandConstant('{#PayloadPath}')) or not ReleaseUpgradeBlock() then
    RaiseException('无法确认新版本注册或解除启用暂停，请重新运行安装程序。');
  ResumeWatcher := False;
end;

procedure RecoverPrivateUpgrade();
var
  ExitCode: Integer;
begin
  if not UpgradeBlocked and not ResumeWatcher then Exit;
  if not ReleaseUpgradeBlock() then begin
    Log('Unable to release the upgrade barrier. Retry Setup.');
    Exit;
  end;
  if ResumeWatcher and not IsAdminInstallMode and not IsAdmin
    and PrivateRegistrationMatches(PreviousPayload) then begin
    ResumeWatcher := False;
    if not Exec(AddBackslash(PreviousPayload) + '{#LauncherName}', '', '', SW_HIDE, ewNoWait, ExitCode) then
      Log('Unable to resume the previous watcher. Reopen the LYwintabs shortcut.');
  end;
end;

procedure DeinitializeSetup();
begin
  RecoverPrivateUpgrade();
end;

function PreparePrivateUpgrade(): String;
var
  Pending: Cardinal;
  Helper, OldTransfer: String;
  ExitCode: Integer;
begin
  Result := '请使用当前账户以普通权限启动安装程序。';
  if IsAdmin then Exit;
  // Both scopes share the same watcher and bar markers. Never stop a machine
  // watcher or dispatch a detach when ownership cannot be established.
  Result := '无法确认旧版安装归属。请检查当前用户与全用户安装及卸载状态后重试。';
  if RegKeyExists(HKLM, '{#ClassKey}\InprocServer32') or RegKeyExists(HKLM, '{#CommandKey}') then begin
    Result := '已检测到全用户版。请重新运行安装程序，选择“为所有用户安装”进行升级。若需改为当前用户版，请先卸载全用户版。'#13#10
      'Choose "Install for all users" to upgrade, or uninstall the all-users version before switching to a per-user installation.';
    Exit;
  end;
  if PreviousPayload = '' then begin
    if RegKeyExists(HKCU, '{#CommandKey}') or RegKeyExists(HKCU, '{#ClassKey}\InprocServer32') then Exit;
  end else if not PrivateRegistrationMatches(PreviousPayload) then Exit;
  if RegValueExists(HKCU, '{#ClassKey}', 'UninstallPending')
    and not ((PreviousPayload <> '') and RegQueryDWordValue(HKCU, '{#ClassKey}', 'UninstallPending', Pending)
      and (Pending = 2)) then Exit;
  Result := '请等待局域网传输结束并关闭互传面板，再重试安装。';
  if (CompareText(PreviousPayload, ExpandConstant('{#PayloadPath}')) <> 0) and not CloseTransferPanel() then Exit;
  if PreviousPayload = '' then begin
    Result := '';
    Exit;
  end;
  Result := '无法准备旧版资源管理器栏交接，请退出并重新运行安装程序。';
  OldTransfer := AddBackslash(PreviousPayload) + '{#TransferPath}';
  if not FileExists(OldTransfer) or not FileExists(AddBackslash(PreviousPayload) + '{#LauncherName}') then begin
    Result := '旧版启动器或互传组件缺失，无法安全交接。请先修复旧版安装。';
    Exit;
  end;
  Helper := ExpandConstant('{tmp}\{#HandoffName}');
  if not FileExists(Helper) then ExtractTemporaryFile('{#HandoffName}');
  if CompareText(GetSHA256OfFile(Helper), '{#LauncherHash}') <> 0 then Exit;
  UpgradeBlocked := RegWriteDWordValue(HKCU, '{#ClassKey}', 'UninstallPending', 2);
  if not UpgradeBlocked then Exit;
  try
    Result := '请等待局域网传输结束并关闭互传面板，再重试安装。';
    if not CloseTransferAt(OldTransfer, '') then Exit;
    Result := '旧版资源管理器栏尚未安全撤下。请结束菜单、对话框或文件操作后重试，必要时正常关闭旧窗口。';
    if not Exec(Helper, '--handoff', '', SW_HIDE, ewWaitUntilTerminated, ExitCode) then Exit;
    ResumeWatcher := ExitCode = $20000001;
    if (ExitCode <> 0) and not ResumeWatcher then begin
      Log('Upgrade handoff failed. Code: ' + IntToStr(ExitCode));
      Exit;
    end;
    // A request already dispatched before the barrier could have started a helper.
    Result := '请等待旧版互传退出后重试安装。';
    if not PrivateRegistrationMatches(PreviousPayload) or not FileExists(OldTransfer)
      or not CloseTransferAt(OldTransfer, '') then Exit;
    Result := '';
  finally
    if Result <> '' then begin
      RecoverPrivateUpgrade();
      if UpgradeBlocked then Result := '无法解除旧版启用暂停，请退出安装后重新运行安装程序。';
    end;
  end;
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  Result := '';
  if IsAdminInstallMode then begin
    Result := MachineInstallScopeError();
    if Result <> '' then begin
      Log(Result);
      Exit;
    end;
    // Machine registration must never point at a user-writable installation.
    if CompareText(RemoveBackslashUnlessRoot(ExpandFileName(ExpandConstant('{app}'))),
      ExpandConstant('{commonpf64}\LYwintabs')) <> 0 then begin
      Result := '为所有用户安装时，请使用 Program Files 下的默认 LYwintabs 目录。';
      Exit;
    end;
    if DirectoryAttributes(ExpandConstant('{app}')) <> $FFFFFFFF then begin
      if (DirectoryAttributes(ExpandConstant('{app}')) and $410) <> $10 then
        Result := '无法使用重解析点或文件作为全用户安装目录。'
      else if (PreviousPayload = '') or (CompareText(ExtractFileDir(PreviousPayload), ExpandConstant('{app}')) <> 0) then
        Result := '全用户安装目录已存在，但没有可识别的旧版安装。请移走现有目录后重试。';
    end;
    if (DirectoryAttributes(ExpandConstant('{#PayloadPath}')) <> $FFFFFFFF)
      and ((DirectoryAttributes(ExpandConstant('{#PayloadPath}')) and $410) <> $10) then
      Result := '无法使用重解析点或文件作为全用户安装目录。';
    if (DirectoryAttributes(ExpandConstant('{#PayloadPath}\Transfer')) <> $FFFFFFFF)
      and ((DirectoryAttributes(ExpandConstant('{#PayloadPath}\Transfer')) and $410) <> $10) then
      Result := '无法使用重解析点或文件作为全用户互传目录。';
    Exit;
  end;
  Result := PreparePrivateUpgrade();
end;

procedure CurStepChanged(Step: TSetupStep);
var
  Command: String;
  HasStartupValue: Boolean;
begin
  if Step <> ssPostInstall then
    Exit;
  if IsAdminInstallMode then
    RegDeleteValue(HKA, '{#ClassKey}', 'UninstallPending');
  HasStartupValue := RegValueExists(HKA, '{#StartupKey}', '{#StartupName}');
  if HasStartupValue then begin
    if (StartupBeforeUpgrade = '')
      or not RegQueryStringValue(HKA, '{#StartupKey}', '{#StartupName}', Command)
      or (CompareText(Command, StartupBeforeUpgrade) <> 0) then
      Exit;
  end;

  if not HasStartupValue and PreserveStartupOptOut then
    Log('Preserved the LYwintabs sign-in opt-out.')
  else if RegWriteStringValue(HKA, '{#StartupKey}', '{#StartupName}', StartupCommand(ExpandConstant('{#PayloadPath}'))) then
    Log('Registered LYwintabs to launch at sign-in.')
  else begin
    Log('Unable to register LYwintabs to launch at sign-in.');
    Exit;
  end;
  if not IsAdminInstallMode and not RegWriteDWordValue(HKA, '{#ClassKey}', '{#StartupConfigured}', 1) then
    Log('Unable to record the LYwintabs sign-in registration state.');
end;

procedure DeinitializeUninstall();
begin
  if AttachBlocked then
    RegDeleteValue(HKA, '{#ClassKey}', 'UninstallPending');
end;

procedure CurUninstallStepChanged(Step: TUninstallStep);
var
  Command: String;
  Dll: String;
  MachineDll: String;
  PrivateRoot: String;
  Handler: String;
  ExitCode: Integer;
  OwnsClass: Boolean;
  OwnsMenu: Boolean;
  MachinePresent: Boolean;
begin
  if Step <> usUninstall then
    Exit;
  if not IsAdminInstallMode then begin
    if IsAdmin then begin
      Log('Private uninstall requires normal user permissions.');
      if not UninstallSilent then
        MsgBox('请以普通权限卸载“仅为我安装”版本。'#13#10
          'Uninstall the per-user version without administrator elevation.', mbError, MB_OK);
      Abort;
    end;
    MachinePresent := RegKeyExists(HKLM, '{#ClassKey}\InprocServer32') or RegKeyExists(HKLM, '{#CommandKey}');
    PrivateRoot := AddBackslash(ExpandFileName(ExpandConstant('{app}')));
    if RegQueryStringValue(HKLM, '{#ClassKey}\InprocServer32', '', MachineDll)
      and (MachineDll <> '')
      and (CompareText(Copy(ExpandFileName(MachineDll), 1, Length(PrivateRoot)), PrivateRoot) = 0) then begin
      Log('Private uninstall blocked because machine registration points into its installation directory.');
      if not UninstallSilent then
        MsgBox('当前用户版与全用户版共用安装目录，已停止卸载。'#13#10
          'Both scopes use this installation directory. Uninstall has stopped.', mbError, MB_OK);
      Abort;
    end;
  end;
  OwnsClass := RegQueryStringValue(HKA, '{#ClassKey}\InprocServer32', '', Dll)
    and (CompareText(Dll, ExpandConstant('{#PayloadPath}\{#PluginName}')) = 0);
  OwnsMenu := OwnsClass and RegQueryStringValue(HKA, '{#CommandKey}', 'ExplorerCommandHandler', Handler)
    and (CompareText(Handler, '{#ClassId}') = 0);
  if OwnsClass then begin
    AttachBlocked := RegWriteDWordValue(HKA, '{#ClassKey}', 'UninstallPending', 1);
    if not AttachBlocked then begin
      Log('Unable to pause LYwintabs attachments.');
      if not UninstallSilent then
        MsgBox('无法暂停 LYwintabs 启用，卸载已停止。', mbError, MB_OK);
      Abort;
    end;
  end;
  if not IsAdminInstallMode and not CloseTransferPanel() then begin
    if not UninstallSilent then
      MsgBox('请完成或取消局域网传输，关闭互传面板后再卸载。', mbError, MB_OK);
    Abort;
  end;
  if OwnsClass and IsAdminInstallMode then
    // Live watchers in each interactive session see the machine pending flag.
    Sleep(1300);
  if OwnsClass and not IsAdminInstallMode and MachinePresent then
    // The watcher and Explorer window markers are shared within the session.
    Log('Skipping session-wide detach for private uninstall while machine registration exists.');
  if OwnsClass and not IsAdminInstallMode and not MachinePresent then begin
    ExitCode := 0;
    if not Exec(ExpandConstant('{#PayloadPath}\{#LauncherName}'), '--detach', '', SW_HIDE,
      ewWaitUntilTerminated, ExitCode) or (ExitCode <> 0) then begin
      Log('Unable to detach LYwintabs or restore Windows colors. Code: ' + IntToStr(ExitCode));
      if not UninstallSilent then
        MsgBox('无法撤下 LYwintabs 或恢复 Windows 配色。若有资源管理器窗口正在操作文件，请等操作完成后正常关闭窗口，再重试卸载。错误代码 ' + IntToStr(ExitCode) + '。', mbError, MB_OK);
      Abort;
    end;
    Log('LYwintabs detached from open Explorer windows and released its Windows color changes.');
  end;
  if RegQueryStringValue(HKA, '{#StartupKey}', '{#StartupName}', Command)
    and (CompareText(Command, StartupCommand(ExpandConstant('{#PayloadPath}'))) = 0) then begin
    if not RegDeleteValue(HKA, '{#StartupKey}', '{#StartupName}') then
      Log('Unable to remove this installation''s launch-at-sign-in command.');
  end;
  if OwnsMenu then begin
    RegDeleteKeyIncludingSubkeys(HKA, '{#CommandKey}');
    DeleteFile(ExpandConstant('{autoprograms}\{#ShortcutName}.lnk'));
    DeleteFile(ExpandConstant('{autodesktop}\{#ShortcutName}.lnk'));
  end;
  if OwnsClass then
    RegDeleteKeyIncludingSubkeys(HKA, '{#ClassKey}');
end;

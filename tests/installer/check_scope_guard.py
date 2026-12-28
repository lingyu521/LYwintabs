"""Static regression checks for the installer. Uses source files only."""

import re
import unittest
from pathlib import Path


SOURCE = Path(__file__).resolve().parents[2]
SCRIPT = (SOURCE / "explorer" / "Install-LYwintabs.iss").read_text(encoding="utf-8-sig")


def section(start, end):
    return SCRIPT.split(start, 1)[1].split(end, 1)[0]


class ScopeGuard(unittest.TestCase):
    def test_all_users_guard_precedes_install_work(self):
        startup = section("function InitializeSetup()", "function CloseTransferAt")
        prepare = section("function PrepareToInstall(", "procedure CurStepChanged")
        self.assertLess(startup.index("MachineInstallScopeError()"), startup.index("RegKeyExists(HKA"))
        self.assertRegex(startup, r"if ScopeError <> '' then begin\s+Log\(ScopeError\);"
                                  r"\s+if not WizardSilent then .*?;\s+Result := False;\s+Exit;")
        self.assertLess(prepare.index("MachineInstallScopeError()"), prepare.index("DirectoryAttributes"))
        self.assertIn("if Result <> '' then begin\n      Log(Result);\n      Exit;", prepare)
        self.assertIn("Result := PreparePrivateUpgrade();", prepare)

    def test_checks_desktop_session_even_after_elevation(self):
        session = section("function SessionUserSid()", "function IsLocalInstalledFile")
        guard = section("function MachineInstallScopeError()", "function InitializeSetup")
        self.assertIn("ProcessIdToSessionId(CurrentProcessId(), SessionId)", session)
        self.assertIn("ShellWindow := DesktopShellWindow();", session)
        self.assertIn("WindowProcessId(ShellWindow, ShellPid)", session)
        self.assertIn("ShellSession <> SessionId", session)
        self.assertIn("OpenDesktopToken(ShellProcess, $0008, Token)", session)
        self.assertIn("ConfirmedPid <> ShellPid", session)
        self.assertIn("Result := TokenUserSid(Token);", session)
        self.assertNotRegex(SCRIPT, r"LookupAccountName|WTSQuerySessionInformation")
        self.assertIn("if not IsAdminInstallMode then Exit;", guard)
        self.assertIn("not RegGetSubkeyNames(HKU, Sid, UserKeys)", guard)
        self.assertNotIn("HKCU", guard)
        self.assertIn("HasPrivatePlugin(Sid + '_Classes')", guard)
        for scope in ("HKU64", "HKU32"):
            self.assertIn(f"HasPrivateUninstaller(Sid, {scope}, Versions)", guard)
        self.assertIn("已有的全用户版可以保留", guard)
        self.assertIn("安装程序不会自动卸载", guard)

    def test_lists_multiple_validated_versions(self):
        sanitizer = section("procedure RememberPrivateVersion", "function HasPrivateUninstaller")
        self.assertIn("Length(Version) > 40", sanitizer)
        self.assertIn("0123456789.-abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ", sanitizer)
        loop = section("function HasPrivateUninstaller", "function MachineInstallScopeError")
        self.assertIn("RememberPrivateVersion(Version, Versions)", loop)
        self.assertNotIn("Exit;", loop.split("for I :=", 1)[1])

    def test_native_token_read_checks_sizes_and_releases_resources(self):
        token = section("function TokenUserSid(", "function SessionUserSid()")
        self.assertIn("QueryTokenUser(Token, 1, 0, 0, Bytes)", token)
        self.assertIn("Written < SizeOf(Sid)", token)
        self.assertIn("BytesRead <> SizeOf(Sid)", token)
        self.assertIn("SetLength(Value, Chars + 1);", token)
        self.assertRegex(token, r"finally\s+FreeLocal\(Text\);")
        self.assertRegex(token, r"finally\s+FreeLocal\(Buffer\);")
        session = section("function SessionUserSid()", "function IsLocalInstalledFile")
        self.assertRegex(session, r"finally\s+CloseDesktopHandle\(Token\);")
        self.assertRegex(session, r"finally\s+CloseDesktopHandle\(ShellProcess\);")

    def test_detects_legacy_installs_but_not_empty_residue(self):
        plugin = section("function HasPrivatePlugin", "function HasPrivateUninstaller")
        uninstaller = section("function HasPrivateUninstaller", "function MachineInstallScopeError")
        ids = set(re.findall(r"\{#(\w*ClassId)\}", plugin))
        self.assertIn("ClassId", ids)
        self.assertIn("LegacyClassId", ids)
        self.assertEqual(len(ids), 23)
        self.assertIn("IsLocalInstalledFile(Dll, '{#PluginName}')", plugin)
        self.assertIn("LYwintabs.Explorer.x64_is1", uninstaller)
        self.assertIn("FileExists(ChangeFileExt(Command, '.dat'))", uninstaller)
        self.assertIn("IsLocalInstalledFile(Command, FileName)", uninstaller)
        self.assertNotRegex(SCRIPT.split("function CurrentProcessId()", 1)[1]
                             .split("function InitializeSetup()", 1)[0],
                             r"\b(?:Exec\w*|RegWrite\w*|RegDelete\w*|DeleteFile)\(")

    def test_private_install_and_uninstall_protection(self):
        prepare = section("function PreparePrivateUpgrade()", "function PrepareToInstall")
        uninstall = SCRIPT.split("procedure CurUninstallStepChanged", 1)[1]
        self.assertIn("RegKeyExists(HKLM, '{#ClassKey}\\InprocServer32')", prepare)
        self.assertIn("not IsAdminInstallMode and not MachinePresent then begin", uninstall)
        self.assertLess(uninstall.index("Private uninstall blocked"), uninstall.index("RegWriteDWordValue"))
        self.assertIn("RegDeleteKeyIncludingSubkeys(HKA, '{#ClassKey}')", uninstall)
        self.assertNotIn("RegDeleteKeyIncludingSubkeys(HKLM", uninstall)


if __name__ == "__main__":
    unittest.main(verbosity=2)

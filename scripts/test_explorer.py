"""Compile isolated native Explorer fixtures with the installed x64 MSVC tools."""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[1]
EXPLORER = ROOT / "explorer"
FIXTURES = ROOT / "tests" / "explorer"
LIBRARIES = ("advapi32 comctl32 dwmapi gdiplus gdi32 ole32 oleaut32 "
             "runtimeobject shell32 uuid uxtheme user32").split()


def msvc_environment():
    if os.environ.get("VSCMD_ARG_TGT_ARCH") == "x64" and shutil.which("cl.exe"):
        return os.environ.copy()
    vswhere = (Path(os.environ["ProgramFiles(x86)"]) /
               "Microsoft Visual Studio" / "Installer" / "vswhere.exe")
    install = subprocess.check_output(
        [vswhere, "-latest", "-products", "*", "-requires",
         "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
         "-property", "installationPath", "-utf8"], encoding="utf-8-sig").strip()
    if not install:
        raise RuntimeError("Install MSVC x64 tools or start an x64 developer prompt.")
    vcvars = Path(install) / "VC/Auxiliary/Build/vcvars64.bat"
    # cmd can drop an inherited PATH longer than 8191 characters, which makes
    # SDK discovery fail. vcvars only needs the Windows tools as its starting PATH.
    windows = Path(os.environ["SystemRoot"])
    base = dict(os.environ)
    base["PATH"] = os.pathsep.join(str(windows / item) for item in
                                  ("System32", ".", "System32/Wbem", "System32/WindowsPowerShell/v1.0"))
    # Keep vcvars' internal pipes in their normal encoding. Only SET emits UTF-16.
    result = subprocess.check_output(
        [os.environ["COMSPEC"], "/d", "/c", "call", str(vcvars), ">nul", "&&",
         os.environ["COMSPEC"], "/d", "/u", "/c", "set"], env=base)
    env = {}
    for line in result.decode("utf-16le").splitlines():
        name, _, value = line.partition("=")
        if name:
            env[name.upper()] = value
    return env


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--suite", choices=["tabs", "bar", "all"], default="all")
    args = parser.parse_args()
    suites = {
        "tabs": [FIXTURES / "TabActionsQa.cpp", EXPLORER / "ExplorerLanguage.cpp"],
        # The fixture includes FavoritesBar.cpp directly to inject no-op system
        # interactions. Link the other plugin sources without loading Explorer.
        "bar": [FIXTURES / "BarStabilityQa.cpp", ROOT / "app/Favorites.cpp",
                *(EXPLORER / f"{name}.cpp" for name in (
                    "AddressBookmarkButton", "BookmarkManager", "ExplorerExtension",
                    "ExplorerIcons", "ExplorerLanguage", "FolderTabs", "WindowsTheme"))],
    }
    env = msvc_environment()
    compiler = shutil.which("cl.exe", path=env["PATH"])
    if not compiler:
        parser.error("cl.exe not found")
    out = ROOT / "out"
    out.mkdir(exist_ok=True)
    if out.resolve() != out:
        parser.error("Test output must stay in the local project directory.")
    for name, sources in suites.items():
        if args.suite not in ("all", name):
            continue
        with tempfile.TemporaryDirectory(prefix="explorer-qa-", dir=out) as work:
            folder = Path(work).resolve()
            if folder.parent != out or not folder.name.startswith("explorer-qa-"):
                raise RuntimeError("Invalid fixture directory")
            exe = folder / f"{name}-qa.exe"
            print(f"Building {name}", flush=True)
            subprocess.run(
                [compiler, "/nologo", "/std:c++20", "/EHsc", "/MT", "/utf-8", "/O2",
                 "/DWINVER=0x0A00", "/D_WIN32_WINNT=0x0A00", "/DWIN32_LEAN_AND_MEAN",
                 "/DNOMINMAX", "/DSTRICT", "/DUNICODE", "/D_UNICODE",
                 f"/I{ROOT / 'app'}", f"/I{EXPLORER}", f"/Fe:{exe}",
                 *sources, "/link", "/INCREMENTAL:NO", *(f"{lib}.lib" for lib in LIBRARIES)],
                cwd=folder, env=env, check=True)
            profile = folder / "profile"
            profile.mkdir()
            child = {**os.environ, "LOCALAPPDATA": str(profile),
                     "LYWINTABS_QA_ROOT": str(profile)}
            subprocess.run([exe], cwd=folder, env=child, check=True, timeout=60)


if __name__ == "__main__":
    main()

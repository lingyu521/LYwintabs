"""Compile a Windows installer from the project's prebuilt release components."""

import argparse
import os
import re
import shutil
import subprocess
import tempfile
from pathlib import Path

from package_retention import (
    local_path, package_hash, package_lock, prune_local_packages, version_key,
)
from windows_version import sync_version


ROOT = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build-tag", required=True)
    parser.add_argument("--plugin", required=True, type=Path)
    parser.add_argument("--launcher", required=True, type=Path)
    parser.add_argument("--transfer", required=True, type=Path)
    parser.add_argument("--source", type=Path, default=ROOT)
    parser.add_argument("--iscc", default=shutil.which("ISCC.exe") or shutil.which("ISCC"))
    parser.add_argument("--diagnostics-config", type=Path)
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    if not args.iscc:
        parser.error("Pass the Inno Setup compiler path using --iscc.")
    if not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9._-]*", args.build_tag):
        parser.error("Build tags must use letters, digits, periods, underscores or hyphens.")

    source_root = args.source.resolve()
    installer = source_root / "explorer" / "Install-LYwintabs.iss"
    source = installer.read_text(encoding="utf-8-sig")
    version_match = re.search(r'^#define\s+PackageVersion\s+"([^"]+)"', source, re.MULTILINE)
    if not version_match:
        parser.error(f"Missing PackageVersion in {installer}")
    version = version_match[1]
    version_key(version)
    # Older installer snapshots predate the version header.
    if (source_root / "explorer/VersionInfo.h").is_file():
        sync_version(source_root)
    out = ROOT / "out"
    default_output = out / f"windows-{version}"
    if source_root.name == "source" and source_root.parent.parent == out:
        default_output = source_root.parent
    output = Path(os.path.abspath(args.output or default_output))
    if output.is_relative_to(out):
        local_path(output, out)
    package_name = f"LYwintabs-Win10-x64-{version}-Setup.exe"
    definitions = {
        "BuildTag": args.build_tag,
        "PluginDll": args.plugin.resolve(),
        "LauncherExe": args.launcher.resolve(),
        "TransferDir": args.transfer.resolve(),
    }
    if args.diagnostics_config is not None:
        if "#ifdef DiagnosticsConfig" not in source:
            parser.error("This installer source does not include DiagnosticsConfig.")
        definitions["DiagnosticsConfig"] = args.diagnostics_config.resolve()

    with package_lock(out):
        required = [definitions["PluginDll"], definitions["LauncherExe"],
                    definitions["TransferDir"] / "LYwintabs.Transfer.exe"]
        if args.diagnostics_config is not None:
            required.append(definitions["DiagnosticsConfig"])
        for path in required:
            if not path.is_file():
                raise FileNotFoundError(path)
        output.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=output, prefix=".installer-") as staging:
            subprocess.run(
                [args.iscc, f"/O{staging}", *(f"/D{key}={value}" for key, value in definitions.items()),
                 str(installer)], check=True
            )
            staged_package = Path(staging) / package_name
            with staged_package.open("rb") as executable:
                if executable.read(2) != b"MZ":
                    raise ValueError(f"Invalid Windows installer: {staged_package}")
            checksum = package_hash(staged_package)
            # Write the records in staging before exposing the release file.
            (Path(staging) / "sha256.txt").write_text(f"{checksum}\n", encoding="ascii")
            (Path(staging) / "build-tag.txt").write_text(f"{args.build_tag}\n", encoding="ascii")
            (Path(staging) / "build-version.txt").write_text(f"{version}\n", encoding="ascii")
            for name in (package_name, "sha256.txt", "build-tag.txt", "build-version.txt"):
                (Path(staging) / name).replace(output / name)
        prune_local_packages(out, output)
    if (output / package_name).is_file():
        print(f"{output / package_name}\n{checksum}")
    else:
        print(f"Verified {package_name}. This version fell outside local retention.")


if __name__ == "__main__":
    main()

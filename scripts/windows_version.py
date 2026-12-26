"""Derive and check Windows release metadata from LYWINTABS_VERSION."""
import argparse
import re
from pathlib import Path

from package_retention import version_key


def sync_version(root, *, write=False):
    header = root / "explorer/VersionInfo.h"
    installer = root / "explorer/Install-LYwintabs.iss"
    project = root / "transfer/LYwintabs.Transfer.csproj"
    text = header.read_text(encoding="utf-8-sig")
    versions = re.findall(r'^#define LYWINTABS_VERSION "([^"]+)"\s*$', text, re.MULTILINE)
    if len(versions) != 1:
        raise ValueError(f"Expected a single LYWINTABS_VERSION in {header}")
    version = versions[0]
    major, minor, patch, _, preview = version_key(version)
    parts = (major, minor, patch, preview)
    if max(parts) > 65535:
        raise ValueError("Windows version components must fit into 16 bits.")
    numeric = ".".join(map(str, parts))
    updates = {
        header: [
            (r"^#define LYWINTABS_FILE_VERSION [0-9,]+", f"#define LYWINTABS_FILE_VERSION {numeric.replace('.', ',')}"),
            (r'^#define LYWINTABS_FILE_VERSION_TEXT "[^"]+"', f'#define LYWINTABS_FILE_VERSION_TEXT "{numeric}"'),
        ],
        installer: [
            (r'^#define PackageVersion "[^"]+"', f'#define PackageVersion "{version}"'),
            (r"^VersionInfoVersion=[0-9.]+", f"VersionInfoVersion={numeric}"),
        ],
        project: [
            (r"<Version>[^<]+</Version>", f"<Version>{version}</Version>"),
            (r"<FileVersion>[^<]+</FileVersion>", f"<FileVersion>{numeric}</FileVersion>"),
        ],
    }
    changes = {}
    for path, rules in updates.items():
        before = after = path.read_bytes().decode("utf-8")
        for pattern, replacement in rules:
            after, count = re.subn(pattern, replacement, after, flags=re.MULTILINE)
            if count != 1:
                raise ValueError(f"Missing or duplicate version field in {path}: {pattern}")
        if after != before:
            changes[path] = after
    if changes and not write:
        names = ", ".join(path.name for path in changes)
        raise ValueError(f"Inconsistent Windows version in {names}. Run scripts/windows_version.py --sync.")
    for path, after in changes.items():
        path.write_bytes(after.encode("utf-8"))
    return version


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sync", action="store_true", help="Update the derived fields.")
    options = parser.parse_args()
    print(sync_version(Path(__file__).resolve().parents[1], write=options.sync))

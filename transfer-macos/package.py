"""Publish a self-contained macOS bundle and preserve Unix modes in its ZIP."""

import argparse
import json
import os
import plistlib
import shutil
import stat
import struct
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET
import zipfile
from pathlib import Path


SOURCE = Path(__file__).resolve().parent
ROOT = SOURCE.parent
APP = "LYwintabs Transfer.app"
EXECUTABLE = "LYwintabs.Transfer.Mac"
PROJECT = SOURCE / f"{EXECUTABLE}.csproj"
RIDS = ("osx-arm64", "osx-x64")

sys.path.insert(0, str(ROOT))
from scripts.package_retention import local_path, package_hash, package_lock, prune_local_packages, version_key


def write_icon(destination):
    ico = (ROOT / "app" / "LYwintabs.ico").read_bytes()
    icon_types = {16: b"icp4", 32: b"icp5", 64: b"icp6", 128: b"ic07", 256: b"ic08"}
    chunks = bytearray()
    for index in range(struct.unpack_from("<H", ico, 4)[0]):
        width, height, _, _, _, _, length, offset = struct.unpack_from("<BBBBHHII", ico, 6 + index * 16)
        image = ico[offset:offset + length]
        icon_type = icon_types.get(width or 256)
        if width == height and icon_type and image.startswith(b"\x89PNG\r\n\x1a\n"):
            chunks.extend(struct.pack(">4sI", icon_type, len(image) + 8) + image)
    if not chunks:
        raise ValueError("The project icon did not contain compatible PNG images.")
    destination.write_bytes(struct.pack(">4sI", b"icns", len(chunks) + 8) + chunks)


def include_notices(publish, resources, rid):
    for name in ("LICENSE", "THIRD-PARTY-NOTICES.md"):
        shutil.copy2(ROOT / name, resources / name)
    licenses = resources / "Licenses"
    shutil.copytree(SOURCE / "licenses", licenses)

    assets = json.loads((SOURCE / "obj" / "project.assets.json").read_text(encoding="utf-8-sig"))
    caches = [Path(cache) for cache in assets["packageFolders"]]
    deps = json.loads((publish / f"{EXECUTABLE}.deps.json").read_text(encoding="utf-8"))
    for identity in deps["libraries"]:
        package, version = identity.lower().split("/")
        if package.startswith(("skiasharp", "harfbuzzsharp")) and not package.endswith((".win32", ".linux")):
            copy_package_notices(caches, package, version, licenses / package)
    runtime = json.loads((publish / f"{EXECUTABLE}.runtimeconfig.json").read_text(encoding="utf-8"))
    for framework in runtime["runtimeOptions"]["includedFrameworks"]:
        name = framework["name"].lower()
        copy_package_notices(caches, f"{name}.runtime.{rid}", framework["version"], licenses / name)


def copy_package_notices(caches, package, version, destination):
    source = next((cache / package / version for cache in caches if (cache / package / version).is_dir()), None)
    if source is None:
        raise FileNotFoundError(f"Package not restored: {package} {version}")
    notices = [path for path in source.iterdir() if path.is_file() and
               path.name.lower() in {"license", "license.txt", "third-party-notices.txt"}]
    if not notices:
        raise FileNotFoundError(f"No license files found for {package} {version}")
    destination.mkdir()
    for notice in notices:
        shutil.copy2(notice, destination / notice.name)


def package(rid, version, output):
    release, _, preview = version.partition("-preview.")
    with tempfile.TemporaryDirectory(dir=output, prefix="bundle-") as scratch:
        stage = Path(scratch)
        contents = stage / APP / "Contents"
        publish = contents / "MacOS"
        resources = contents / "Resources"
        resources.mkdir(parents=True)
        subprocess.run(["dotnet", "publish", str(PROJECT), "-c", "Release", "-r", rid,
                        "--self-contained", "true", "-p:DebugType=None", "-p:DebugSymbols=false",
                        "-o", str(publish)], check=True, cwd=ROOT)

        with (publish / EXECUTABLE).open("rb") as binary:
            magic, cpu = struct.unpack("<II", binary.read(8))
        expected = {"osx-arm64": 0x0100000C, "osx-x64": 0x01000007}[rid]
        if magic != 0xFEEDFACF or cpu != expected:
            raise ValueError(f"Published apphost has the wrong Mach-O architecture: {rid}")

        (contents / "Info.plist").write_bytes(plistlib.dumps({
            "CFBundleDevelopmentRegion": "en",
            "CFBundleExecutable": EXECUTABLE,
            "CFBundleIdentifier": "io.github.lingyu521.lywintabs.transfer",
            "CFBundleDisplayName": "LYwintabs Transfer",
            "CFBundleName": "LYwintabs Transfer",
            "CFBundleIconFile": "LYwintabs.icns",
            "CFBundlePackageType": "APPL",
            "CFBundleShortVersionString": release,
            "CFBundleVersion": preview or release,
            "LSMinimumSystemVersion": "14.0",
            "NSHighResolutionCapable": True,
            "NSLocalNetworkUsageDescription": "Find nearby devices and send or receive files on your local network.",
        }))
        chinese = resources / "zh-Hans.lproj"
        chinese.mkdir()
        (chinese / "InfoPlist.strings").write_bytes(plistlib.dumps({
            "NSLocalNetworkUsageDescription": "查找同一局域网中的设备，以便发送和接收文件。",
        }))
        write_icon(resources / "LYwintabs.icns")
        include_notices(publish, resources, rid)

        name = archive_name(version, rid)
        archive_path = stage / name
        with zipfile.ZipFile(archive_path, "w", zipfile.ZIP_DEFLATED, compresslevel=6) as archive:
            for path in sorted((stage / APP).rglob("*")):
                if not path.is_file():
                    continue
                entry = zipfile.ZipInfo(path.relative_to(stage).as_posix())
                executable = path.parent == publish and (path.name in {EXECUTABLE, "createdump"} or path.suffix == ".dylib")
                entry.create_system = 3
                entry.external_attr = (stat.S_IFREG | (0o755 if executable else 0o644)) << 16
                entry.compress_type = zipfile.ZIP_DEFLATED
                with path.open("rb") as source, archive.open(entry, "w") as dest:
                    shutil.copyfileobj(source, dest)
        with zipfile.ZipFile(archive_path) as archive:
            if corrupt := archive.testzip():
                raise ValueError(f"Could not verify the ZIP entry {corrupt}: {name}")
        archive_path.replace(output / name)
        return name


def archive_name(version, rid):
    return f"LYwintabs-Transfer-macOS-{version}-{rid.removeprefix('osx-')}.zip"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--rid", choices=RIDS, action="append")
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    version = ET.parse(PROJECT).findtext("./PropertyGroup/Version")
    if not version:
        raise ValueError("Missing application version")
    version_key(version)
    out = ROOT / "out"
    output = Path(os.path.abspath(args.output or out / f"macos-transfer-{version}"))
    if output.is_relative_to(out):
        local_path(output, out)
    with package_lock(out):
        output.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=output, prefix=".archives-") as scratch:
            staging = Path(scratch)
            names = {package(rid, version, staging) for rid in dict.fromkeys(args.rid or RIDS)}
            hashes = []
            for rid in RIDS:
                name = archive_name(version, rid)
                archive = (staging if name in names else output) / name
                if archive.is_file():
                    hashes.append(package_hash(archive))
            manifest = staging / "SHA256SUMS.txt"
            manifest.write_text("\n".join(hashes) + "\n", encoding="utf-8")
            for name in sorted(names):
                (staging / name).replace(output / name)
            manifest.replace(output / manifest.name)
        prune_local_packages(out, output)
    for name in sorted(names):
        if (output / name).is_file():
            print(output / name)
        else:
            print(f"Verified {name}. This version fell outside local retention.")
    print("\n".join(hashes))


if __name__ == "__main__":
    main()

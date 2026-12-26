"""Keep the most recent local LYwintabs releases and retire old build output."""

import errno
import hashlib
import json
import os
import re
import shutil
import stat
import tempfile
import time
from contextlib import contextmanager
from pathlib import Path


KEEP_VERSIONS = 5
VERSION = r"\d+\.\d+\.\d+(?:-preview\.\d+)?"
WINDOWS_PACKAGE = re.compile(
    rf"LYwintabs-(?:Win10|Windows)-x64-(?P<version>{VERSION})(?:-1809-test)?(?:-Setup\.exe|(?:-Setup)?\.zip)"
    rf"|LYwintabs-(?P<portable>{VERSION})-win-x64\.zip", re.IGNORECASE
)
MAC_PACKAGE = re.compile(
    rf"LYwintabs-Transfer-macOS-(?P<version>{VERSION})-(?:arm64|x64)\.zip", re.IGNORECASE
)
LEGACY_BUILD = re.compile(r"\d{8}-preview\.?(\d+)(?:-[A-Za-z0-9._-]+)?")
GENERATED_WINDOWS_DIRS = (
    "Transfer", "Transfer-final", "source/out/obj", "source/out/explorer",
    "source/transfer/bin", "source/transfer/obj",
)


def version_key(version):
    version = version.lower()
    if not re.fullmatch(VERSION, version):
        raise ValueError(f"Unsupported package version: {version}")
    release, _, preview = version.partition("-preview.")
    return (*map(int, release.split(".")), not preview, int(preview or 0))


def linked(path):
    try:
        info = path.lstat()
    except FileNotFoundError:
        return False
    return stat.S_ISLNK(info.st_mode) or bool(
        getattr(info, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT
    )


def local_path(path, out):
    """Validate both the lexical path and the actual directory chain."""
    if not path.is_relative_to(out):
        raise ValueError(f"Path is outside the local output directory: {path}")
    relative = path.relative_to(out)
    if any(linked(out / part) for part in (relative, *relative.parents)):
        raise ValueError(f"Local output uses a link or junction: {path}")
    if not path.resolve().is_relative_to(out.resolve()):
        raise ValueError(f"Path is outside the local output directory: {path}")
    return path


@contextmanager
def package_lock(out):
    local_path(out, out)
    out.mkdir(exist_ok=True)
    lock_path = local_path(out / ".package.lock", out)
    with lock_path.open("a+b") as lock:
        if os.name == "nt":
            import msvcrt

            while True:
                lock.seek(0)
                try:
                    # Windows supports a byte-range lock past EOF.
                    msvcrt.locking(lock.fileno(), msvcrt.LK_NBLCK, 1)
                    break
                except OSError as error:
                    if error.errno not in (errno.EACCES, errno.EAGAIN, errno.EDEADLK):
                        raise
                    time.sleep(0.2)
        else:
            import fcntl

            fcntl.flock(lock.fileno(), fcntl.LOCK_EX)
        yield


def package_hash(path):
    if path.stat().st_size == 0:
        raise ValueError(f"Empty package: {path}")
    with path.open("rb") as package:
        return f"{hashlib.file_digest(package, 'sha256').hexdigest()}  {path.name}"


def legacy_version(directory):
    tag = directory / "build-tag.txt"
    if linked(tag) or not tag.is_file() or tag.stat().st_size > 1024:
        return None
    version = directory / "build-version.txt"
    if not linked(version) and version.is_file() and version.stat().st_size < 128:
        value = version.read_text(encoding="ascii", errors="replace").strip()
        if re.fullmatch(VERSION, value):
            return version_key(value)
    match = LEGACY_BUILD.fullmatch(tag.read_text(encoding="utf-8-sig", errors="replace").strip())
    return version_key(f"0.1.0-preview.{match[1]}") if match else None


def package_directories(out, output):
    directories = {out, output}
    directories.update(path for path in out.iterdir() if not linked(path) and path.is_dir())
    index = local_path(out / ".package-directories.json", out)
    if not index.exists() and len(output.relative_to(out).parts) < 2:
        return directories
    recorded = json.loads(index.read_text(encoding="utf-8")) if index.exists() else []
    if not isinstance(recorded, list) or not all(isinstance(name, str) for name in recorded):
        raise ValueError(f"Invalid package directory index: {index}")
    nested = {output.relative_to(out).as_posix()} if len(output.relative_to(out).parts) >= 2 else set()
    for name in recorded:
        relative = Path(name)
        if relative.anchor or ".." in relative.parts or len(relative.parts) < 2:
            continue
        path = out / relative
        try:
            local_path(path, out)
        except ValueError:
            continue
        if path.is_dir():
            nested.add(relative.as_posix())
            directories.add(path)
    if sorted(nested) != recorded:
        with tempfile.TemporaryDirectory(dir=out, prefix=".retention-") as scratch:
            updated = Path(scratch) / index.name
            updated.write_text(json.dumps(sorted(nested)) + "\n", encoding="utf-8")
            updated.replace(index)
    return directories


def prune_local_packages(out, output):
    """Rotate successful outputs under out while the caller holds package_lock."""
    if not output.is_relative_to(out):
        return
    local_path(output, out)
    directories = package_directories(out, output)
    packages = {"Windows": {}, "macOS": {}}
    windows_builds = {}
    for directory in sorted(directories):
        local_path(directory, out)
        per_folder = set()
        built_version = legacy_version(directory) if directory != out else None
        for path in directory.iterdir():
            if linked(path) or not path.is_file():
                continue
            if match := WINDOWS_PACKAGE.fullmatch(path.name):
                key = version_key(match["version"] or match["portable"])
                packages["Windows"].setdefault(key, []).append(path)
                per_folder.add(key)
            elif match := MAC_PACKAGE.fullmatch(path.name):
                key = version_key(match["version"])
                packages["macOS"].setdefault(key, []).append(path)
        if built_version is not None:
            windows_builds[directory] = max(per_folder | {built_version})

    for platform, versions in packages.items():
        expired = sorted(versions, reverse=True)[KEEP_VERSIONS:]
        for version in expired:
            for package in versions[version]:
                try:
                    local_path(package, out).unlink(missing_ok=True)
                    print(f"Removed old {platform} package: {package.relative_to(out)}")
                except (OSError, ValueError) as error:
                    print(f"Could not remove {package}: {error}")

    build_versions = set(windows_builds.values()) | set(packages["Windows"])
    kept_builds = set(sorted(build_versions, reverse=True)[:KEEP_VERSIONS])
    for directory, version in windows_builds.items():
        if version in kept_builds:
            continue
        for relative in GENERATED_WINDOWS_DIRS:
            path = directory / relative
            try:
                local_path(path, out)
                if path.is_dir():
                    # Keep the build's optional deployment configuration with its evidence.
                    if (path / "diagnostics-endpoint.json").exists():
                        for child in path.iterdir():
                            if child.name == "diagnostics-endpoint.json" or linked(child):
                                continue
                            local_path(child, out)
                            if child.is_dir():
                                shutil.rmtree(child)
                            else:
                                child.unlink()
                    else:
                        shutil.rmtree(path)
                    print(f"Removed old Windows build output: {path.relative_to(out)}")
            except (OSError, ValueError) as error:
                print(f"Could not remove {path}: {error}")

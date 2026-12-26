import contextlib
import importlib.util
import io
import subprocess
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import package_windows
from package_retention import prune_local_packages, version_key
from windows_version import sync_version


class PackageRetentionTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.out = self.root / "out"
        self.out.mkdir()
        self.enterContext(contextlib.redirect_stdout(io.StringIO()))

    def put(self, relative, data=b"fixture"):
        path = self.root / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
        return path

    def windows(self, version):
        return self.put(f"out/windows-{version}/LYwintabs-Win10-x64-0.1.0-preview.{version}-Setup.exe")

    def mac(self, version, arch):
        return self.put(f"out/mac-{version}/LYwintabs-Transfer-macOS-0.1.0-preview.{version}-{arch}.zip")

    def make_version_fixture(self):
        self.put("explorer/VersionInfo.h",
                 b'#define LYWINTABS_VERSION "1.2.3-preview.10"\r\n'
                 b'#define LYWINTABS_FILE_VERSION 1,2,3,9\r\n'
                 b'#define LYWINTABS_FILE_VERSION_TEXT "1.2.3.9"\r\n')
        self.put("explorer/Install-LYwintabs.iss",
                 b'#define PackageVersion "1.2.3-preview.9"\nVersionInfoVersion=1.2.3.9\n')
        return self.put("transfer/LYwintabs.Transfer.csproj",
                        b'<Version>1.2.3-preview.9</Version>\n<FileVersion>1.2.3.9</FileVersion>')

    def test_version_drift_requires_explicit_sync_and_keeps_line_endings(self):
        project = self.make_version_fixture()
        with self.assertRaisesRegex(ValueError, "Inconsistent Windows version"):
            sync_version(self.root)
        self.assertIn(b"preview.9", project.read_bytes())
        self.assertEqual(sync_version(self.root, write=True), "1.2.3-preview.10")
        self.assertIn(b"1,2,3,10\r\n", (self.root / "explorer/VersionInfo.h").read_bytes())
        self.assertIn(b"1.2.3.10</FileVersion>", project.read_bytes())
        self.assertEqual(sync_version(self.root), "1.2.3-preview.10")

    def test_invalid_or_duplicate_metadata_never_partially_syncs(self):
        project = self.make_version_fixture()
        header = self.root / "explorer/VersionInfo.h"
        original = header.read_bytes()
        project.write_bytes(project.read_bytes() * 2)
        with self.assertRaisesRegex(ValueError, "duplicate version field"):
            sync_version(self.root, write=True)
        self.assertEqual(header.read_bytes(), original)
        header.write_bytes(original.replace(b"preview.10", b"preview.65536"))
        with self.assertRaisesRegex(ValueError, "16 bits"):
            sync_version(self.root, write=True)

    def test_rotates_versions_independently_and_keeps_both_architectures(self):
        versions = (2, 5, 8, 9, 10, 11, 12)
        windows = {v: self.windows(v) for v in versions}
        macos = {(v, arch): self.mac(v, arch) for v in (2, 3, 4, 5, 6, 7) for arch in ("arm64", "x64")}
        zip_copy = self.put("out/multiple/LYwintabs-0.1.0-preview.9-win-x64.zip")
        expired_zip = self.put("out/multiple/LYwintabs-0.1.0-preview.5-win-x64.zip")
        checks = [self.put("out/windows-2/qa-runtime.zip"), self.put("out/windows-2/验收.md"),
                  self.put("out/review-1/artifacts/LYwintabs-Win10-x64-0.1.0-preview.1-Setup.exe")]

        prune_local_packages(self.out, windows[12].parent)
        self.assertEqual([v for v, path in windows.items() if path.exists()], [8, 9, 10, 11, 12])
        self.assertEqual({v for v, arch in macos if macos[v, arch].exists()}, {3, 4, 5, 6, 7})
        self.assertEqual(sum(path.exists() for path in macos.values()), 10)
        self.assertTrue(zip_copy.exists())
        self.assertFalse(expired_zip.exists())
        self.assertTrue(all(path.exists() for path in checks))
        self.assertGreater(version_key("0.1.0"), version_key("0.1.0-preview.100"))

    def test_old_build_outputs_expire_with_or_without_archived_installer(self):
        for version in range(48, 55):
            name = f"out/candidate-{version}"
            if version == 49:
                self.put(f"{name}/build-tag.txt", b"custom-build-tag\n")
                self.put(f"{name}/build-version.txt", b"0.1.0-preview.49\n")
            else:
                self.put(f"{name}/build-tag.txt", f"20261202-preview{version}-test\n".encode())
            self.put(f"{name}/source/out/obj/FavoritesBar.obj")
            self.put(f"{name}/Transfer/coreclr.dll")
            self.put(f"{name}/Transfer/diagnostics-endpoint.json")
            self.put(f"{name}/source/explorer/FavoritesBar.cpp")
            self.put(f"{name}/qa/trace.log")
        package = self.windows(54)
        prune_local_packages(self.out, package.parent)

        for version in range(48, 55):
            candidate = self.out / f"candidate-{version}"
            self.assertEqual((candidate / "source/out/obj").exists(), version >= 50)
            self.assertEqual((candidate / "Transfer/coreclr.dll").exists(), version >= 50)
            self.assertTrue((candidate / "Transfer/diagnostics-endpoint.json").exists())
            self.assertTrue((candidate / "source/explorer/FavoritesBar.cpp").exists())
            self.assertTrue((candidate / "qa/trace.log").exists())

    def test_external_output_does_not_rotate_project(self):
        installers = [self.windows(v) for v in range(1, 7)]
        external = self.root / "external"
        external.mkdir()
        prune_local_packages(self.out, external)
        self.assertTrue(all(path.exists() for path in installers))

    def test_nested_package_output_stays_in_rotation_on_later_build(self):
        oldest = self.put("out/custom/folders/LYwintabs-Transfer-macOS-0.1.0-preview.1-arm64.zip")
        prune_local_packages(self.out, oldest.parent)
        newer = [self.mac(v, "arm64") for v in range(2, 7)]
        prune_local_packages(self.out, newer[-1].parent)
        self.assertFalse(oldest.exists())
        self.assertTrue(all(path.exists() for path in newer))

    def test_linked_build_outputs_are_skipped(self):
        old = self.out / "old"
        self.put("out/old/build-tag.txt", b"20261202-preview1-test\n")
        outside = self.put("external/untouched.dll")
        try:
            (old / "Transfer").symlink_to(outside.parent, target_is_directory=True)
        except OSError as error:
            self.skipTest(str(error))
        for version in range(2, 7):
            self.windows(version)
        prune_local_packages(self.out, self.out)
        self.assertTrue(outside.exists())
        self.assertTrue((old / "Transfer").is_symlink())

    def test_windows_entry_rotates_only_after_compiler_success(self):
        candidate_source = self.out / "win-candidate" / "source"
        source = self.put("out/win-candidate/source/explorer/Install-LYwintabs.iss",
                          b'#define PackageVersion "0.1.0-preview.6"\n')
        plugin = self.put("inputs/LYwintabs.Explorer.dll")
        launcher = self.put("inputs/LYwintabs.Launcher.exe")
        transfer = self.put("inputs/transfer/LYwintabs.Transfer.exe")
        installers = [self.windows(v) for v in range(1, 6)]
        argv = ["package_windows", "--iscc", "fixture", "--build-tag", "20261202-preview6-test",
                "--plugin", str(plugin), "--launcher", str(launcher), "--transfer", str(transfer.parent),
                "--source", str(candidate_source)]

        def compile_installer(command, check):
            self.assertEqual(Path(command[-1]), source)
            staging = Path(next(arg[2:] for arg in command if arg.startswith("/O")))
            (staging / "LYwintabs-Win10-x64-0.1.0-preview.6-Setup.exe").write_bytes(b"MZfixture")

        with patch.object(package_windows, "ROOT", self.root), patch("sys.argv", argv):
            with patch.object(package_windows.subprocess, "run", side_effect=subprocess.CalledProcessError(1, "fixture")):
                with self.assertRaises(subprocess.CalledProcessError):
                    package_windows.main()
            self.assertTrue(all(path.exists() for path in installers))
            with patch.object(package_windows.subprocess, "run", side_effect=compile_installer):
                package_windows.main()
        self.assertFalse(installers[0].exists())
        self.assertTrue(all(path.exists() for path in installers[1:]))
        self.assertTrue((candidate_source.parent / "sha256.txt").is_file())
        self.assertEqual((candidate_source.parent / "build-version.txt").read_text().strip(), "0.1.0-preview.6")

    def test_mac_entry_waits_for_all_requested_architectures(self):
        spec = importlib.util.spec_from_file_location(
            "mac_package", Path(__file__).resolve().parents[1] / "transfer-macos" / "package.py"
        )
        mac = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(mac)
        project = self.put("mac.csproj", b"<Project><PropertyGroup><Version>0.1.0-preview.6</Version></PropertyGroup></Project>")
        old = [self.mac(v, "arm64") for v in range(1, 6)]

        def archive(rid, version, staging):
            name = mac.archive_name(version, rid)
            (staging / name).write_bytes(b"verified fixture")
            return name

        def archive_with_failure(rid, version, staging):
            if rid == "osx-x64":
                raise OSError("fixture publish failed")
            return archive(rid, version, staging)

        with patch.object(mac, "ROOT", self.root), patch.object(mac, "PROJECT", project), patch("sys.argv", ["package.py"]):
            with patch.object(mac, "package", side_effect=archive_with_failure):
                with self.assertRaises(OSError):
                    mac.main()
            self.assertTrue(all(path.exists() for path in old))
            self.assertEqual(list(self.out.rglob("LYwintabs-Transfer-macOS-0.1.0-preview.6-*.zip")), [])
            with patch.object(mac, "package", side_effect=archive):
                mac.main()
        self.assertFalse(old[0].exists())
        self.assertEqual(len(list(self.out.rglob("LYwintabs-Transfer-macOS-0.1.0-preview.6-*.zip"))), 2)

if __name__ == "__main__":
    unittest.main()

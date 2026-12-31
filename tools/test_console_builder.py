"""ROM-free tests for the standalone console builder and release payload."""
import contextlib
import hashlib
import importlib.util
import io
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest import mock
from package_console_builder import package

ROOT = Path(__file__).resolve().parent.parent
SPEC = importlib.util.spec_from_file_location("console_builder", ROOT / "tools/build-consoles.py")
builder = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(builder)


class BuilderTests(unittest.TestCase):
    def test_cli_errors_before_build(self):
        for args in ([], ["--rom", "missing"], ["--dreamcast"], ["--vita", "--ips", "missing"],
                     ["--rom", "missing", "--dreamcast", "--jobs", "0"]):
            with contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit) as exit:
                builder.main(args)
            self.assertEqual(exit.exception.code, 2)

    def test_rom_validation_and_header_normalization(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "ROM with spaces.nes"
            data = bytearray(builder.HEADER + bytes(2 * builder.BANK_SIZE))
            data[8:16] = b"metadata"
            path.write_bytes(data)
            with self.assertRaisesRegex(ValueError, "revision"):
                builder.load_rom(path)
            # Synthetic data tests layout/normalization without distributing a ROM.
            with mock.patch.object(builder.zlib, "crc32", return_value=0x9881d1b4) as crc:
                normalized = builder.load_rom(path)
                self.assertEqual(normalized[:16], builder.HEADER)
                self.assertEqual(normalized[16:], data[16:])
                self.assertEqual(crc.call_args.args[0], normalized)
                for at, value in ((6, 0x14), (7, 8), (4, 7), (5, 15)):
                    altered = bytearray(data); altered[at] = value; path.write_bytes(altered)
                    with self.assertRaises(ValueError):
                        builder.load_rom(path)
            path.write_bytes(b"NES\x1a")
            with self.assertRaisesRegex(ValueError, "size"):
                builder.load_rom(path)

    def test_missing_or_unresponsive_docker_is_actionable(self):
        for reply in ("windows\n", subprocess.TimeoutExpired(["docker", "info"], 30),
                      subprocess.CalledProcessError(1, ["docker", "info"])):
            with mock.patch.object(builder.sys, "platform", "linux"), \
                 mock.patch.object(builder, "load_rom", return_value=builder.HEADER), \
                 mock.patch.object(builder.shutil, "which", return_value="/bin/tool"), \
                 mock.patch.object(builder.subprocess, "check_output", **(
                     {"side_effect": reply} if isinstance(reply, Exception) else {"return_value": reply})), \
                 contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()) as error:
                self.assertEqual(builder.main(["--rom", "unused", "--dreamcast"]), 1)
                self.assertIn("Docker" if not isinstance(reply, subprocess.CalledProcessError) else "Console build failed", error.getvalue())

    def test_ips_records_rle_and_immutable_input(self):
        source = bytes(range(64))
        patch = b"PATCH\x00\x00\x14\x00\x03abc\x00\x00\x20\x00\x00\x00\x04zEOF"
        expected = bytearray(source);expected[20:23] = b"abc";expected[32:36] = b"zzzz"
        self.assertEqual(builder.apply_ips(patch, source), expected)
        self.assertEqual(builder.apply_ips(patch + len(source).to_bytes(3, "big"), source), expected)
        self.assertEqual(source, bytes(range(64)))
        for bad in (b"PATCHEO", b"PATCH\x00\x00", b"PATCH\x00\x00\x20\x00\x03a",
                    b"PATCH\x00\x00\x20\x00\x00\x00\x00zEOF",
                    b"PATCH\x00\x00\x40\x00\x01xEOF", patch + b"\x00\x00\x10",
                    patch + b"\x00\x00\x40trailing", b"PATCH\x00\x00\x00\x00\x01x"):
            with self.assertRaises(ValueError):
                builder.apply_ips(bad, source)

    def test_patch_is_validated_but_not_preapplied(self):
        rom = builder.HEADER + bytes(2 * builder.BANK_SIZE)
        with tempfile.TemporaryDirectory() as folder:
            patch = Path(folder) / "optional patch.ips"
            patch.write_bytes(b"PATCH\x00\x00\x20\x00\x01xEOF")
            with self.assertRaisesRegex(ValueError, "Unsupported"):
                builder.load_patch(patch, rom)
            with mock.patch.object(builder, "fingerprint", side_effect=(0xF219EAA37D480772, 0x33A4CEA26F36D136)):
                self.assertEqual(builder.load_patch(patch, rom), patch.read_bytes())
            self.assertEqual(rom[32], 0)

    @unittest.skipUnless(shutil.which("git"), "Git unavailable")
    def test_actual_git_checkout_pins_commit(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder);origin = root / "origin";origin.mkdir()
            def git(*args):
                return subprocess.check_output(["git", "-c", "user.name=Builder Test", "-c", "user.email=test@example.invalid",
                    "-c", "commit.gpgsign=false", "-c", "core.hooksPath=" + str(root / "empty-hooks"), *args], cwd=origin, stderr=subprocess.STDOUT)
            git("init", "--quiet")
            (origin / "tools/dreamcast").mkdir(parents=True)
            (origin / "tools/dreamcast/build-native.sh").write_text("#!/bin/sh\n# GOLGO_CONSOLE_BUILDER_PROTOCOL=1\n")
            (origin / "tools/vita").mkdir(parents=True)
            (origin / "tools/vita/build.sh").write_text("#!/bin/sh\n# GOLGO_CONSOLE_BUILDER_PROTOCOL=1\n# GOLGO_VITA_EXTERNAL_DATA=1\n")
            git("add", ".");git("commit", "--quiet", "-m", "Fixture")
            revision = git("rev-parse", "HEAD").decode().strip()
            with contextlib.redirect_stdout(io.StringIO()):
                actual = builder.checkout(str(origin), revision, root / "checkout with spaces")
            self.assertEqual(actual, revision)
            with contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(builder.checkout(str(origin),revision,root/"vita checkout",("vita",)),revision)
                self.assertEqual(builder.checkout(str(origin),revision,root/"both checkout",("dreamcast","vita")),revision)
            (origin / "tools/dreamcast/build-native.sh").write_text("#!/bin/sh\n")
            git("add", ".");git("commit", "--quiet", "-m", "Incompatible fixture")
            incompatible = git("rev-parse", "HEAD").decode().strip()
            with self.assertRaisesRegex(ValueError, "not compatible"):
                builder.checkout(str(origin), incompatible, root / "old revision")
            # A Dreamcast-only incompatibility must not reject a Vita-only request.
            with contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(builder.checkout(str(origin),incompatible,root/"vita only",("vita",)),incompatible)
            with self.assertRaises(ValueError):
                builder.checkout(str(origin), "--upload-pack=oops", root / "unused")

    def test_docker_command_handles_paths_patch_and_failures(self):
        with tempfile.TemporaryDirectory() as folder:
            source = Path(folder) / "source with spaces";result = source / "dist/console/dreamcast"
            result.mkdir(parents=True)
            (result / "Golgo13-Native.cdi").write_bytes(b"fixture")
            (result / "golgo13-native.elf").write_bytes(b"fixture")
            for patched in (False, True):
                process = mock.MagicMock();process.__enter__.return_value = process
                process.stdout = ["build progress\n"];process.wait.return_value = 0
                with mock.patch.object(builder, "run") as pull, mock.patch.object(builder.subprocess, "Popen", return_value=process) as popen, \
                     mock.patch.object(builder.os, "getuid", return_value=1000, create=True), \
                     mock.patch.object(builder.os, "getgid", return_value=1000, create=True), contextlib.redirect_stdout(io.StringIO()):
                    self.assertEqual(builder.build_console("dreamcast", source, Path(folder) / "cache", 3, patched, Path(folder) / "build.log"), result)
                pull.assert_called_once_with(["docker", "pull", builder.DREAMCAST_IMAGE])
                command = popen.call_args.args[0]
                self.assertIn(str(source) + ":/work", command)
                self.assertIn("GOLGO_NATIVE_BUILD_JOBS=3", command)
                self.assertEqual("GOLGO_NATIVE_DC_IPS=assets/decensor.ips" in command, patched)
            process.wait.return_value = 5
            with mock.patch.object(builder, "run"), mock.patch.object(builder.subprocess, "Popen", return_value=process), \
                 mock.patch.object(builder.os, "getuid", return_value=1000, create=True), \
                 mock.patch.object(builder.os, "getgid", return_value=1000, create=True), contextlib.redirect_stdout(io.StringIO()), \
                 self.assertRaisesRegex(ValueError, "Build log"):
                builder.build_console("dreamcast", source, Path(folder), 1, False, Path(folder) / "failed.log")

    def test_vita_selector_and_container_package(self):
        args=builder.parser().parse_args(["--rom","fixture.nes","--vita","--dreamcast"])
        self.assertEqual(args.targets,["vita","dreamcast"])
        with tempfile.TemporaryDirectory() as folder:
            root=Path(folder);source=root/"source with spaces";result=source/"dist/console/vita"
            result.mkdir(parents=True)
            for name in ("Golgo13-Vita.vpk","golgo13-vita.elf"):(result/name).write_bytes(b"fixture")
            for patched in (False,True):
                process=mock.MagicMock();process.__enter__.return_value=process
                process.stdout=["Vita build\n"];process.wait.return_value=0
                with mock.patch.object(builder,"run") as pull, mock.patch.object(builder.subprocess,"Popen",return_value=process) as popen, \
                     mock.patch.object(builder.os,"getuid",return_value=1000,create=True), \
                     mock.patch.object(builder.os,"getgid",return_value=1000,create=True),contextlib.redirect_stdout(io.StringIO()):
                    self.assertEqual(builder.build_console("vita",source,root/"cache",2,patched,root/"vita.log"),result)
                pull.assert_called_once_with(["docker","pull",builder.VITA_IMAGE])
                command=popen.call_args.args[0]
                self.assertEqual(command[-3:],[builder.VITA_IMAGE,"bash","tools/vita/build.sh"])
                self.assertNotIn("GOLGO_NATIVE_VITA_IPS=assets/decensor.ips",command)
                self.assertNotIn("GOLGO_NATIVE_DC_IPS=assets/decensor.ips",command)

    @unittest.skipIf(os.name == "nt", "Full orchestration requires Linux paths")
    def test_vita_build_is_rom_free_with_optional_external_files(self):
        rom=builder.HEADER+bytes(2*builder.BANK_SIZE)
        with tempfile.TemporaryDirectory() as folder:
            root=Path(folder)
            def checkout(repository,ref,source,targets):
                source.mkdir()
                for name in ('LICENSE','THIRD_PARTY_NOTICES.md'):(source/name).write_text('fixture')
                return 'c'*40
            def build(target,source,cache,jobs,has_patch,log):
                self.assertEqual(target,'vita')
                self.assertFalse((source/'assets').exists())
                result=source/'dist/console/vita';result.mkdir(parents=True)
                (result/'Golgo13-Vita.vpk').write_bytes(b'ROM-free fixture')
                return result
            for supplied in (False,True):
                with self.subTest(supplied=supplied),mock.patch.object(builder,'load_rom',return_value=rom) as load, \
                     mock.patch.object(builder,'load_patch',return_value=b'optional'), \
                     mock.patch.object(builder.shutil,'which',return_value='/bin/tool'), \
                     mock.patch.object(builder,'run'), \
                     mock.patch.object(builder.subprocess,'check_output',return_value='linux\n'), \
                     mock.patch.object(builder,'checkout',side_effect=checkout), \
                     mock.patch.object(builder,'build_console',side_effect=build),contextlib.redirect_stdout(io.StringIO()):
                    output=root/str(supplied)
                    args=['--vita','--work-dir',str(root/'work'),'--output',str(output)]
                    if supplied:args+=['--rom',str(root/'game.nes'),'--ips',str(root/'patch.ips')]
                    self.assertEqual(builder.main(args),0)
                    self.assertEqual(load.called,supplied)
                    result=next(output.iterdir());external=result/'ux0/data/Golgo13Recomp'
                    self.assertEqual(external.exists(),supplied)
                    if supplied:
                        self.assertEqual((external/'golgo13tse.nes').read_bytes(),rom)
                        self.assertEqual((external/'decensor.ips').read_bytes(),b'optional')
                    self.assertEqual((result/'Golgo13-Vita.vpk').read_bytes(),b'ROM-free fixture')
                    self.assertIn('Game data in package: no',(result/'BUILD-INFO.txt').read_text())

    @unittest.skipIf(os.name == "nt", "Full orchestration requires Linux paths")
    def test_fresh_workspaces_and_optional_ips(self):
        rom = builder.HEADER + bytes(2 * builder.BANK_SIZE)
        observed = []
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            def checkout(repository, ref, source, targets):
                source.mkdir();(source / "LICENSE").write_text("fixture")
                (source / "THIRD_PARTY_NOTICES.md").write_text("fixture")
                return "a" * 40
            def build(target, source, cache, jobs, has_patch, log):
                self.assertEqual((source / "assets/prg.bin").read_bytes(), rom[16:16 + builder.BANK_SIZE])
                self.assertEqual((source / "assets/decensor.ips").exists(), has_patch)
                observed.append(source)
                result = source / "dist/console/dreamcast";result.mkdir(parents=True)
                (result / "Golgo13-Native.cdi").write_bytes(b"fixture")
                return result
            with mock.patch.object(builder, "load_rom", return_value=rom), mock.patch.object(builder, "load_patch", return_value=b"optional"), \
                 mock.patch.object(builder.shutil, "which", return_value="/bin/tool"), mock.patch.object(builder, "run"), \
                 mock.patch.object(builder.subprocess, "check_output", return_value="linux\n"), \
                 mock.patch.object(builder, "checkout", side_effect=checkout), mock.patch.object(builder, "build_console", side_effect=build), \
                 contextlib.redirect_stdout(io.StringIO()):
                common = ["--rom", str(root / "game.nes"), "--dreamcast", "--dreamcast", "--work-dir", str(root / "cache"), "--output", str(root / "output")]
                self.assertEqual(builder.main(common + ["--ips", str(root / "patch.ips")]), 0)
                self.assertEqual(builder.main(common), 0)
            self.assertEqual(len(set(observed)), 2)
            outputs = list((root / "output").iterdir());self.assertEqual(len(outputs), 2)
            for output in outputs:
                self.assertIn("Source commit: " + "a" * 40, (output / "BUILD-INFO.txt").read_text())
                self.assertIn("Golgo13-Native.cdi", (output / "SHA256SUMS.txt").read_text())

    def test_release_script_is_standalone_and_pinned(self):
        with tempfile.TemporaryDirectory() as folder, contextlib.redirect_stdout(io.StringIO()):
            target = package("b" * 40, Path(folder))
            result = subprocess.check_output([sys.executable, str(target), "--version"], cwd=folder, text=True)
            self.assertIn("b" * 40, result)
            self.assertNotIn("development", result)
            self.assertEqual(target.with_name(target.name + ".sha256").read_text().split()[0], hashlib.sha256(target.read_bytes()).hexdigest())
            subprocess.run([sys.executable, str(target), "--help"], cwd=folder, check=True, stdout=subprocess.DEVNULL)
            for ref in ("", "../wrong", "x;echo", "-bad"):
                with self.assertRaises(ValueError):
                    package(ref, Path(folder))


if __name__ == "__main__":
    unittest.main()

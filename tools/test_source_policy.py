"""Regress repository/source-package exclusions without deleting local inputs."""
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest
import zipfile
from source_policy import ROOT, SourcePolicy, check_index
from verify_dependency_policy import check_archive


class SourcePolicyTests(unittest.TestCase):
    def setUp(self):
        self.policy = SourcePolicy()

    def samples(self):
        return [*self.policy.files,
                'src/native/new_feature.cpp', 'decomp/gameplay.hpp',
                'cmake/toolchains/example.cmake', 'tests/new_test.cpp',
                '.github/workflows/desktop.yml', 'shaders/custom/example.glsl',
                'DECOMP_ANALYSIS.md', 'REFERENCE_HISTORY.md', 'extra-features.txt',
                'docs/native-maze-world.md', 'docs/history/README-development.md',
                'decomp/maze_room.md', 'decomp/fceux_capture_inventory.json',
                'decomp/references.zip', 'tools/inspect_rom.py',
                'tools/analyze_frame_log.py', 'tools/performance/CMakeLists.txt',
                'tools/new_probe.py', 'tools/dreamcast/native-map-input.txt',
                'src/vendor/third_party.cpp', 'src/_deps/third_party.hpp',
                'src/__pycache__/cache.cpp', 'src/CMakeFiles/generated.cpp',
                'out/build/source.cpp', 'golgo13tse.nes', 'decensor.ips',
                'assets/prg.bin', '.local/notes.md', 'src/native/local.nes']

    def test_required_files_and_ignore_rules(self):
        self.assertEqual((ROOT / '.gitignore').read_text(encoding='utf-8'), self.policy.gitignore())
        names = {p.relative_to(ROOT).as_posix() for p in self.policy.source_files()}
        self.assertTrue(self.policy.files <= names)
        self.assertIn('src/native/main.cpp', names)
        self.assertNotIn('decomp/fceux_capture_inventory.json', names)
        self.assertNotIn('docs/native-maze-world.md', names)

    def test_documentation_links(self):
        for name in self.policy.files:
            if not name.endswith('.md'):
                continue
            text = (ROOT / name).read_text(encoding='utf-8')
            for link in re.findall(r'!?\[[^]]*\]\(([^)]+)\)', text):
                if '://' in link or link.startswith('#'):
                    continue
                target = (ROOT / name).parent / link.split('#')[0]
                relative = os.path.relpath(target, ROOT).replace('\\', '/')
                self.assertTrue(target.is_file(), (name, link))
                self.assertTrue(self.policy.includes(relative), (name, link))

    @unittest.skipUnless(shutil.which('git'), 'Git unavailable')
    def test_gitignore_matches_policy(self):
        with tempfile.TemporaryDirectory() as folder:
            options = {'cwd': folder, 'capture_output': True}
            if os.name == 'nt':
                options['creationflags'] = subprocess.CREATE_NO_WINDOW
            subprocess.run(['git', 'init', '-q'], check=True, **options)
            (Path(folder) / '.gitignore').write_text(self.policy.gitignore(), encoding='utf-8')
            samples = self.samples()
            # Include every existing reference/tool path, not just examples.
            for tree in ('docs', 'tools', 'decomp', 'src', 'tests', 'cmake', 'shaders', 'packaging'):
                samples.extend(p.relative_to(ROOT).as_posix() for p in (ROOT / tree).rglob('*')
                               if p.is_file() and '__pycache__' not in p.parts)
            samples = sorted(set(samples))
            result = subprocess.run(['git', 'check-ignore', '--no-index', '--stdin', '-z'],
                                    input=('\0'.join(samples) + '\0').encode(), **options)
            self.assertIn(result.returncode, (0, 1), result.stderr)
            ignored = set(os.fsdecode(result.stdout).strip('\0').split('\0'))
            for name in samples:
                self.assertEqual(name not in ignored, self.policy.includes(name), name)

    @unittest.skipUnless(shutil.which('git'), 'Git unavailable')
    def test_forced_reference_file_rejected(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            options = {'cwd': root, 'capture_output': True, 'check': True}
            if os.name == 'nt':
                options['creationflags'] = subprocess.CREATE_NO_WINDOW
            subprocess.run(['git', 'init', '-q'], **options)
            (root / 'source-files.json').write_bytes((ROOT / 'source-files.json').read_bytes())
            (root / '.gitignore').write_text(self.policy.gitignore(), encoding='utf-8')
            (root / 'DECOMP_ANALYSIS.md').write_text('local reference')
            subprocess.run(['git', 'add', '-f', 'DECOMP_ANALYSIS.md'], **options)
            with self.assertRaisesRegex(ValueError, 'already tracked'):
                check_index(root, SourcePolicy(root), required=True)
            self.assertTrue((root / 'DECOMP_ANALYSIS.md').is_file())

    def test_reference_in_source_archive_rejected(self):
        with tempfile.TemporaryDirectory() as folder:
            archive = Path(folder) / 'source.zip'
            with zipfile.ZipFile(archive, 'w') as out:
                out.writestr('release/dependencies.json', '{}')
                out.writestr('release/source-files.json', (ROOT / 'source-files.json').read_bytes())
                out.writestr('release/docs/private-reference.md', 'reference')
            with self.assertRaisesRegex(ValueError, 'outside source allowlist'):
                check_archive(archive)


if __name__ == '__main__':
    unittest.main()

"""Exercise offline integrity failures and rejection of already tracked dependencies."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest
import zipfile
from verify_dependency_policy import check_archive, check_index, forbidden_source

ROOT = Path(__file__).resolve().parent.parent


class DependencyPolicyTests(unittest.TestCase):
    def test_paths(self):
        for path in ('vendor/stb/stb_image.h', 'out/dependencies/sources/code.cpp',
                     'build-native/_deps/code.cpp', 'src/vendor/foo.cpp', 'include/ymfm_opn.h',
                     'cache/sources/sdl2-2.32.10/src/video.c', 'cache/archives/stb-013ac3.tar.gz',
                     'cache/sources/sdl2_vita-2956d557/src/video.c'):
            self.assertTrue(forbidden_source(path), path)
        for path in ('dependencies.json', 'cmake/Dependencies.cmake',
                     'src/platform/dreamcast/video_module.c', 'packaging/licenses/gcc/COPYING3'):
            self.assertFalse(forbidden_source(path), path)

    def test_archive(self):
        with tempfile.TemporaryDirectory() as folder:
            archive = Path(folder)/'source.zip'
            with zipfile.ZipFile(archive, 'w') as out:
                out.writestr('release/dependencies.json', '{}')
                out.writestr('release/vendor/ymfm/src/ymfm_opn.cpp', '')
            with self.assertRaisesRegex(ValueError, 'Third-party'):
                check_archive(archive)

    @unittest.skipUnless(shutil.which('git'), 'Git unavailable')
    def test_already_tracked_vendor_rejected(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            options = {'cwd': root, 'check': True, 'capture_output': True}
            if os.name == 'nt': options['creationflags'] = subprocess.CREATE_NO_WINDOW
            subprocess.run(['git', 'init', '-q'], **options)
            (root/'vendor').mkdir();(root/'vendor/code.cpp').write_text('// fixture')
            subprocess.run(['git', 'add', 'vendor/code.cpp'], **options)
            (root/'.gitignore').write_text('vendor/\n')
            with self.assertRaisesRegex(ValueError, 'are tracked'):
                check_index(root, required=True)

    @unittest.skipUnless(shutil.which('cmake'), 'CMake unavailable')
    def test_vita_offline_requires_its_own_verified_archive(self):
        vita=json.loads((ROOT/'dependencies.json').read_text())['dependencies']['sdl2_vita']
        with tempfile.TemporaryDirectory() as folder:
            cache=Path(folder)/'cache'
            command=['cmake','-DGOLGO_DEPENDENCIES_OFFLINE=ON','-DGOLGO_DEPENDENCY_SET=vita',
                     f'-DGOLGO_DEPENDENCY_CACHE={cache.as_posix()}','-P','tools/fetch-dependencies.cmake']
            options={'cwd':ROOT,'capture_output':True,'text':True}
            if os.name=='nt':options['creationflags']=subprocess.CREATE_NO_WINDOW
            missing=subprocess.run(command,**options)
            self.assertNotEqual(missing.returncode,0)
            self.assertIn('Offline dependency missing',missing.stderr)
            self.assertIn('sdl2_vita-',missing.stderr)
            (cache/'archives').mkdir(exist_ok=True)
            (cache/'archives'/f'sdl2_vita-{vita["revision"]}.tar.gz').write_bytes(b'wrong source')
            invalid=subprocess.run(command,**options)
            self.assertNotEqual(invalid.returncode,0)
            self.assertIn('SHA256 mismatch for cached sdl2_vita',invalid.stderr)

    @unittest.skipUnless(shutil.which('cmake'), 'CMake unavailable')
    def test_offline_missing_and_bad_hash(self):
        manifest = json.loads((ROOT/'dependencies.json').read_text())
        sdl = manifest['dependencies']['sdl2']
        with tempfile.TemporaryDirectory() as folder:
            cache = Path(folder)/'cache'
            options = {'cwd': ROOT, 'capture_output': True, 'text': True}
            if os.name == 'nt': options['creationflags'] = subprocess.CREATE_NO_WINDOW
            command = ['cmake', '-DGOLGO_DEPENDENCIES_OFFLINE=ON', f'-DGOLGO_DEPENDENCY_CACHE={cache.as_posix()}',
                       '-P', 'tools/fetch-dependencies.cmake']
            result = subprocess.run(command, **options)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn('Offline dependency missing', result.stderr)
            (cache/'archives').mkdir(exist_ok=True)
            (cache/'archives'/f'sdl2-{sdl["revision"]}.tar.gz').write_bytes(b'bad archive')
            result = subprocess.run(command, **options)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn('SHA256 mismatch for cached', result.stderr)
            command[2] = f'-DGOLGO_DEPENDENCY_CACHE={(ROOT/"unignored-cache-test").as_posix()}'
            result = subprocess.run(command, **options)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn('under ignored out/', result.stderr)


if __name__ == '__main__':
    unittest.main()

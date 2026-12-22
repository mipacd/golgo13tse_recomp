"""Share one source allowlist between Git, CI and the source archive."""
import argparse
from fnmatch import fnmatchcase
import json
import os
from pathlib import Path, PurePosixPath
import shutil
import subprocess

ROOT = Path(__file__).resolve().parent.parent


class SourcePolicy:
    def __init__(self, root=ROOT, manifest=None):
        self.root = Path(root)
        if manifest is None:
            manifest = json.loads((self.root / 'source-files.json').read_text(encoding='utf-8'))
        self.trees = manifest['trees']
        self.files = set(manifest['files'])
        for name in [*self.trees, *self.files]:
            if not name or '\\' in name or name.startswith('/') or any(
                    part in {'.', '..'} for part in name.split('/')):
                raise ValueError('Invalid source policy path: ' + name)

    def includes(self, name):
        path = PurePosixPath(name.replace('\\', '/'))
        if path.is_absolute() or any(p in {'..', '__pycache__', 'CMakeFiles', 'node_modules'} for p in path.parts):
            return False
        # A broad code pattern must never admit private inputs/build caches.
        from verify_dependency_policy import forbidden_source
        if forbidden_source(path.as_posix()):
            return False
        if path.as_posix() in self.files:
            return True
        return any(path.as_posix().startswith(tree + '/') and
                   any(fnmatchcase(path.name, pattern) for pattern in patterns)
                   for tree, patterns in self.trees.items())

    def source_files(self):
        missing = [name for name in sorted(self.files) if not (self.root / name).is_file()]
        if missing:
            raise ValueError('Required source files missing: ' + ', '.join(missing))
        result = {self.root / name for name in self.files}
        for tree in self.trees:
            result.update(path for path in (self.root / tree).rglob('*') if path.is_file())
        return sorted(path for path in result if not path.is_symlink() and
                      self.includes(path.relative_to(self.root).as_posix()) and
                      not any(p.is_symlink() for p in path.parents if p != self.root))

    def gitignore(self):
        lines = ['# Generated from source-files.json by tools/source_policy.py --write-ignore.',
                 '# Local reference notes and analysis tools stay on disk but are not committed.',
                 '/*']
        for tree, patterns in self.trees.items():
            lines += ['', '!/' + tree + '/', '/' + tree + '/**', '!/' + tree + '/**/']
            lines += ['!/' + tree + '/**/' + pattern for pattern in patterns]
        # Exact documentation/tool paths reopen only their containing directories.
        parents = set()
        for name in self.files:
            parents.update(p.as_posix() for p in PurePosixPath(name).parents if p.as_posix() != '.')
        for parent in sorted(parents, key=lambda p: (p.count('/'), p)):
            if parent not in self.trees and not any(parent.startswith(t + '/') for t in self.trees):
                lines += ['!/' + parent + '/', '/' + parent + '/*']
        lines += [''] + ['!/' + name for name in sorted(self.files)]
        # These override code wildcards even when nested under an approved tree.
        lines += ['', '# Generated/private directories and third-party implementations.',
                  '**/vendor/', '**/_deps/', '**/.local/', '**/_internal/',
                  '**/__pycache__/', '**/CMakeFiles/', '**/node_modules/',
                  '**/stb_image.h', '**/ymfm_*', '**/startup_support.c', '**/startup_support.h']
        return '\n'.join(lines) + '\n'


def check_index(root, policy, required=False):
    git = shutil.which('git')
    options = {'cwd': root, 'capture_output': True}
    if os.name == 'nt':
        options['creationflags'] = subprocess.CREATE_NO_WINDOW
    if git:
        # Trust only this explicitly selected workspace for this invocation.
        command = [git, '-c', 'safe.directory=' + root.resolve().as_posix()]
        top = subprocess.run(command + ['rev-parse', '--show-toplevel'], **options)
        if top.returncode == 0:
            if Path(os.fsdecode(top.stdout).strip()).resolve() != root.resolve():
                raise ValueError('Run the source audit from the project Git root')
            result = subprocess.run(command + ['ls-files', '-z'], **options)
            if result.returncode:
                raise ValueError('Cannot inspect Git index')
            tracked = [os.fsdecode(n) for n in result.stdout.split(b'\0') if n]
            rejected = [name for name in tracked if not policy.includes(name)]
            if rejected:
                raise ValueError('Files outside source allowlist are already tracked; '
                                 '.gitignore does not untrack them: ' + ', '.join(rejected[:20]))
            print(f'PASS: {len(tracked)} tracked files comply with source allowlist')
            return
    if required:
        raise ValueError('Git index unavailable')
    print('Git index unavailable; file policy and archive checks remain available.')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--root', type=Path, default=ROOT)
    parser.add_argument('--write-ignore', action='store_true')
    parser.add_argument('--require-git', action='store_true')
    args = parser.parse_args()
    try:
        policy = SourcePolicy(args.root)
        ignore = args.root / '.gitignore'
        if args.write_ignore:
            ignore.write_text(policy.gitignore(), encoding='utf-8', newline='\n')
        if ignore.read_text(encoding='utf-8') != policy.gitignore():
            raise ValueError('.gitignore is stale; run tools/source_policy.py --write-ignore')
        files = policy.source_files()
        print(f'PASS: {len(files)} approved source files; .gitignore matches manifest')
        check_index(args.root, policy, args.require_git)
    except ValueError as error:
        parser.exit(1, str(error) + '\n')

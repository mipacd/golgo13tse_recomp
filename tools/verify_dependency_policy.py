"""Check authored source packages and the Git index for vendored implementations."""
import argparse
import json
import os
from pathlib import Path, PurePosixPath
import shutil
import subprocess
import zipfile


def forbidden_source(name):
    path = PurePosixPath(name.replace('\\', '/'))
    if any(p in {'vendor', '_deps', '.local', '_internal'} for p in path.parts):
        return True
    if any(p.lower().startswith(('sdl2-', 'sdl2_vita-', 'ymfm-', 'stb-', 'console_video-')) for p in path.parts):
        return True
    if path.parts and (path.parts[0] in {'out', 'dist', 'build', 'dependencies'} or path.parts[0].startswith(('build-', 'recompiled'))):
        return True
    return path.name in {'stb_image.h', 'startup_support.c', 'startup_support.h'} or path.name.startswith('ymfm_')


def check_archive(path):
    with zipfile.ZipFile(path) as archive:
        for entry in archive.infolist():
            relative = '/'.join(PurePosixPath(entry.filename).parts[1:])
            if forbidden_source(relative):
                raise ValueError('Third-party/generated source in archive: ' + entry.filename)
        if not any(PurePosixPath(e.filename).name == 'dependencies.json' for e in archive.infolist()):
            raise ValueError('Source archive is missing dependency pins')
        from source_policy import SourcePolicy
        manifests = [e for e in archive.infolist() if PurePosixPath(e.filename).name == 'source-files.json']
        if len(manifests) != 1:
            raise ValueError('Source archive is missing its source allowlist')
        policy = SourcePolicy(manifest=json.loads(archive.read(manifests[0])))
        for entry in archive.infolist():
            if entry.is_dir():
                continue
            relative = '/'.join(PurePosixPath(entry.filename).parts[1:])
            if not policy.includes(relative):
                raise ValueError('File outside source allowlist in archive: ' + relative)
    print('PASS: source archive excludes dependency implementations: ' + str(path))


def check_index(root, required=False):
    git = shutil.which('git')
    options = {'cwd': root, 'capture_output': True}
    if os.name == 'nt':
        options['creationflags'] = subprocess.CREATE_NO_WINDOW
    if git:
        status = subprocess.run([git, 'rev-parse', '--show-toplevel'], **options)
        if status.returncode == 0:
            top = Path(os.fsdecode(status.stdout).strip()).resolve()
            if top != root.resolve():
                raise ValueError('Run the dependency audit from the project Git root')
            result = subprocess.run([git, 'ls-files', '-z'], **options)
            if result.returncode:
                raise ValueError('Cannot inspect the Git index')
            tracked = [os.fsdecode(n) for n in result.stdout.split(b'\0') if n]
            invalid = [n for n in tracked if forbidden_source(n)]
            if invalid:
                raise ValueError('Dependency/generated files are tracked; .gitignore does not untrack them: ' + ', '.join(invalid[:20]))
            print(f'PASS: Git index contains no dependency implementations ({len(tracked)} files checked)')
            return
    if required:
        raise ValueError('Git index is required for this check')
    print('Git index unavailable; only source-package checks can be performed here.')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--root', type=Path, default=Path(__file__).resolve().parent.parent)
    parser.add_argument('--archive', type=Path)
    parser.add_argument('--require-git', action='store_true')
    args = parser.parse_args()
    try:
        check_index(args.root, args.require_git)
        if args.archive:
            check_archive(args.archive)
    except ValueError as error:
        parser.exit(1, str(error) + '\n')

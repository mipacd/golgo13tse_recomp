"""Verify a ROM-free desktop ZIP/tarball; optionally write its SHA256 sidecar."""
import argparse
import hashlib
from pathlib import Path, PurePosixPath
import tarfile
import zipfile


def verify(path):
    if zipfile.is_zipfile(path):
        with zipfile.ZipFile(path) as archive:
            files = {i.filename: archive.read(i) for i in archive.infolist() if not i.is_dir()}
    else:
        with tarfile.open(path) as archive:
            members = archive.getmembers()
            if any(not (m.isfile() or m.isdir()) for m in members):
                raise ValueError('Links/devices are not allowed in release packages')
            files = {m.name: archive.extractfile(m).read() for m in members if m.isfile()}
    for name in files:
        p = PurePosixPath(name)
        if p.is_absolute() or '..' in p.parts or '\\' in name:
            raise ValueError('Unsafe archive member: ' + name)
    roots = {PurePosixPath(n).parts[0] for n in files}
    if len(roots) != 1:
        raise ValueError('Expected one top-level release folder')
    prefix = next(iter(roots)) + '/'
    files = {n[len(prefix):]: data for n, data in files.items()}
    for name in files:
        p = PurePosixPath(name)
        if p.suffix.lower() in {'.md', '.txt'}:
            prose = files[name].lower()
            if any(term in prose for term in (b'nesrecomp', b'dreamhal')):
                raise ValueError('Obsolete component reference in release documentation: ' + name)
        if p.suffix.lower() in {'.nes', '.ips', '.bin', '.dll', '.o', '.obj', '.a', '.lib'} and not name.startswith('licenses/'):
            raise ValueError('Unexpected data/dependency in static release: ' + name)
        if any(x.lower() in {'assets', 'vendor', '_internal', 'recompiled', 'native-saves'} for x in p.parts):
            raise ValueError('Development data in release: ' + name)
    required = {'README.txt', 'LICENSE', 'THIRD_PARTY_NOTICES.md', 'licenses/SDL2.txt',
                'licenses/YMFM.txt', 'licenses/stb.txt', 'shaders/LICENSE'}
    if required - files.keys():
        raise ValueError('Missing release files: ' + str(sorted(required - files.keys())))
    executables = [n for n in ('golgo13', 'golgo13.exe') if n in files]
    if len(executables) != 1:
        raise ValueError('Expected one game executable')
    binary = files[executables[0]]
    if not (binary.startswith(b'MZ') or binary.startswith(b'\x7fELF') or
            binary[:4] in (b'\xcf\xfa\xed\xfe', b'\xca\xfe\xba\xbe', b'\xca\xfe\xba\xbf')):
        raise ValueError('Unrecognized desktop executable')
    print(f'PASS: {path.name}: {len(files)} files; no ROM, IPS, extracted assets or runtime DLLs')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('archives', nargs='+', type=Path)
    parser.add_argument('--checksums', action='store_true')
    args = parser.parse_args()
    for archive in args.archives:
        verify(archive)
        if args.checksums:
            digest = hashlib.sha256(archive.read_bytes()).hexdigest()
            archive.with_name(archive.name + '.sha256').write_text(digest + '  ' + archive.name + '\n', encoding='utf-8')

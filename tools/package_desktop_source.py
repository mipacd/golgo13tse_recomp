"""Create an explicit, ROM-free source archive without local build artifacts."""
import argparse
import hashlib
from pathlib import Path
import re
import zipfile
from source_policy import SourcePolicy

ROOT = Path(__file__).resolve().parent.parent
def inputs():
    return SourcePolicy(ROOT).source_files()


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path, default=ROOT / 'out/packages')
    args = parser.parse_args()
    version = re.search(r'"([0-9.]+)"', (ROOT / 'cmake/Version.cmake').read_text()).group(1)
    prefix = f'Golgo13-{version}-source'
    args.output.mkdir(parents=True, exist_ok=True)
    archive = args.output / (prefix + '.zip')
    files = inputs()
    with zipfile.ZipFile(archive, 'w', zipfile.ZIP_DEFLATED) as out:
        for path in files:
            name = path.relative_to(ROOT).as_posix()
            # Stable metadata; build scripts get executable permission on Unix.
            info = zipfile.ZipInfo(prefix + '/' + name, (2026, 1, 1, 0, 0, 0))
            info.compress_type = zipfile.ZIP_DEFLATED
            info.create_system = 3
            info.external_attr = (0o100755 if path.suffix in {'.sh', '.command'} else 0o100644) << 16
            out.writestr(info, path.read_bytes())
    from verify_dependency_policy import check_archive
    check_archive(archive)
    digest = hashlib.sha256(archive.read_bytes()).hexdigest()
    archive.with_name(archive.name + '.sha256').write_text(digest + '  ' + archive.name + '\n', encoding='utf-8')
    print(f'{archive}: {len(files)} source files, SHA256 {digest}')

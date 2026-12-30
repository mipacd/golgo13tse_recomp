"""Package the standalone console builder, pinned to a release source revision."""
import argparse
import hashlib
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parent.parent


def package(ref, output):
    if not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9._/-]*", ref) or ".." in ref:
        raise ValueError("Use a source commit, tag or branch without shell syntax")
    version = re.search(r'"([0-9.]+)"', (ROOT / "cmake/Version.cmake").read_text()).group(1)
    script = (ROOT / "tools/build-consoles.py").read_text(encoding="utf-8")
    for key, previous, value in (("BUILDER_VERSION", "development", version), ("DEFAULT_REF", "main", ref)):
        marker = f'{key} = "{previous}"'
        if script.count(marker) != 1:
            raise ValueError("Builder metadata marker missing/ambiguous: " + key)
        script = script.replace(marker, f"{key} = {value!r}")
    output.mkdir(parents=True, exist_ok=True)
    target = output / f"Golgo13-{version}-console-builder.py"
    target.write_bytes(script.encode("utf-8"))
    target.chmod(0o755)
    digest = hashlib.sha256(target.read_bytes()).hexdigest()
    target.with_name(target.name + ".sha256").write_text(digest + "  " + target.name + "\n", encoding="utf-8")
    print(f"{target}: source ref {ref}, SHA256 {digest}")
    return target


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ref", required=True, help="Release source commit (recommended), tag or branch")
    parser.add_argument("--output", type=Path, default=ROOT / "out/packages")
    args = parser.parse_args()
    try:
        package(args.ref, args.output)
    except ValueError as error:
        parser.exit(1, str(error) + "\n")

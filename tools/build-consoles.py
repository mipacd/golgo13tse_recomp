#!/usr/bin/env python3
"""Standalone Linux/WSL console builder; no checkout or pip packages required."""
import argparse
import hashlib
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import zlib

# The release packager replaces these two assignments with immutable metadata.
BUILDER_VERSION = "development"
DEFAULT_REF = "main"
DEFAULT_REPOSITORY = "https://github.com/mipacd/golgo13tse_recomp.git"
DREAMCAST_IMAGE = "kallistios/dc-kos-toolchain@sha256:759066b3bc0d162d7e1fec4f20107446f5df255f57a8c6b80d10b44723107b56"
VITA_IMAGE = "vitasdk/vitasdk@sha256:c09e4feba9e481f5c51ed6b1f1de4e6596c183a187aebc65ba3779102cc4290f"
TOOLCHAINS = {"dreamcast": DREAMCAST_IMAGE, "vita": VITA_IMAGE}
HEADER = bytes((78, 69, 83, 26, 8, 16, 16, 0, 0, 0, 0, 0, 0, 0, 0, 0))
BANK_SIZE = 131072
ROM_SIZE = 16 + 2 * BANK_SIZE


def input_path(value):
    # Quoted Windows paths are convenient when invoking the builder from WSL.
    if re.match(r"^[A-Za-z]:[\\/]", value) and shutil.which("wslpath"):
        value = subprocess.check_output(["wslpath", "-u", value], text=True).rstrip("\r\n")
    return Path(value).expanduser().resolve()


def load_rom(path):
    if path.stat().st_size != ROM_SIZE:
        raise ValueError("ROM size is unsupported; supply the unmodified North American iNES ROM.")
    rom = path.read_bytes()
    if (rom[:4] != HEADER[:4] or rom[6] & 4 or rom[7] & 12 or
            ((rom[6] >> 4) | (rom[7] & 0xf0)) != 1 or rom[4:6] != HEADER[4:6]):
        raise ValueError("Unsupported ROM layout; supply the unmodified North American iNES ROM.")
    normalized = HEADER + rom[16:]
    if zlib.crc32(normalized) != 0x9881d1b4:
        raise ValueError("Unsupported ROM revision; do not pre-apply the decensor patch.")
    return normalized


def apply_ips(patch, source):
    """Match the game's bounded IPS format, including RLE and optional EOF size."""
    if not 8 <= len(patch) <= 4 * 1024 * 1024 or not patch.startswith(b"PATCH"):
        raise ValueError("Invalid decensor IPS header/size.")
    result = bytearray(source)
    cursor = 5

    def take(size):
        nonlocal cursor
        if cursor + size > len(patch):
            raise ValueError("Truncated decensor IPS record.")
        data = patch[cursor:cursor + size]
        cursor += size
        return data

    while cursor < len(patch):
        raw_offset = take(3)
        if raw_offset == b"EOF":
            if cursor != len(patch):
                if int.from_bytes(take(3), "big") != len(source) or cursor != len(patch):
                    raise ValueError("Decensor IPS must not resize the ROM or contain trailing data.")
            return bytes(result)
        offset = int.from_bytes(raw_offset, "big")
        length = int.from_bytes(take(2), "big")
        if length:
            data = take(length)
        else:
            count = int.from_bytes(take(2), "big")
            if not count:
                raise ValueError("Invalid empty IPS RLE record.")
            data = take(1) * count
        if offset + len(data) > len(result):
            raise ValueError("Decensor IPS writes outside the supported ROM.")
        result[offset:offset + len(data)] = data
    raise ValueError("Decensor IPS is missing EOF.")


def fingerprint(data):
    value = 14695981039346656037
    for byte in data:
        value = ((value ^ byte) * 1099511628211) & 0xffffffffffffffff
    return value


def load_patch(path, rom):
    if not 8 <= path.stat().st_size <= 4 * 1024 * 1024:
        raise ValueError("Invalid decensor IPS size.")
    patch = path.read_bytes()
    edited = apply_ips(patch, rom)
    if edited[:16] != HEADER or (
            fingerprint(edited[16:16 + BANK_SIZE]), fingerprint(edited[16 + BANK_SIZE:])) != (
                0xF219EAA37D480772, 0x33A4CEA26F36D136):
        raise ValueError("Unsupported decensor IPS content; supply the supported anticensorship patch.")
    return patch


def run(command, cwd=None):
    subprocess.run(command, cwd=cwd, check=True)


def checkout(repository, ref, destination, targets=("dreamcast",)):
    if not ref or ref.startswith("-") or any(c.isspace() for c in ref):
        raise ValueError("Source ref must be a branch, tag or commit without spaces/leading '-'.")
    run(["git", "init", "--quiet", str(destination)])
    run(["git", "-C", str(destination), "remote", "add", "--", "origin", repository])
    run(["git", "-C", str(destination), "fetch", "--depth", "1", "--no-tags", "--", "origin", ref])
    run(["git", "-C", str(destination), "checkout", "--quiet", "--detach", "FETCH_HEAD"])
    revision = subprocess.check_output(["git", "-C", str(destination), "rev-parse", "HEAD"], text=True).strip()
    if not re.fullmatch(r"[0-9a-f]{40,64}", revision):
        raise ValueError("Git did not return a source commit.")
    for target in set(targets):
        script = "tools/dreamcast/build-native.sh" if target == "dreamcast" else "tools/vita/build.sh"
        entry = destination / script
        if not entry.is_file():
            raise ValueError(f"Selected source revision does not contain the {target} builder.")
        if "# GOLGO_CONSOLE_BUILDER_PROTOCOL=1" not in entry.read_text(encoding="utf-8"):
            raise ValueError("Selected source revision is not compatible with this console builder; choose a matching/newer release ref.")
        if target == "vita" and "# GOLGO_VITA_EXTERNAL_DATA=1" not in entry.read_text(encoding="utf-8"):
            raise ValueError("Selected source predates ROM-free Vita packages; choose a matching/newer source ref.")
    return revision


def build_console(target, source, cache, jobs, has_patch, log):
    image = TOOLCHAINS[target]
    prefix = "DC" if target == "dreamcast" else "VITA"
    script = "tools/dreamcast/build-native.sh" if target == "dreamcast" else "tools/vita/build.sh"
    print(f"Downloading/checking the pinned {target} toolchain...", flush=True)
    run(["docker", "pull", image])
    command = ["docker", "run", "--rm", "--init", "--user", f"{os.getuid()}:{os.getgid()}",
               "--volume", f"{source}:/work", "--volume", f"{cache}:/golgo-dependencies",
               "--workdir", "/work", "--env", "GOLGO_NATIVE_DEPENDENCY_CACHE=/golgo-dependencies",
               "--env", f"GOLGO_NATIVE_BUILD_JOBS={jobs}",
               "--env", "GOLGO_NATIVE_DC_SKIP_GPU_PROBES=1",
               "--env", f"GOLGO_NATIVE_{prefix}_OUTPUT=dist/console/{target}"]
    if has_patch and target == "dreamcast":
        command += ["--env", f"GOLGO_NATIVE_{prefix}_IPS=assets/decensor.ips"]
    command += [image, "bash", script]
    with log.open("w", encoding="utf-8") as stream:
        with subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                              text=True, encoding="utf-8", errors="replace") as process:
            for line in process.stdout:
                print(line, end="", flush=True)
                stream.write(line)
                stream.flush()
            if process.wait():
                raise ValueError(f"{target} build failed. Build log: {log}")
    result = source / f"dist/console/{target}"
    required = ("Golgo13-Native.cdi", "golgo13-native.elf") if target == "dreamcast" else ("Golgo13-Vita.vpk", "golgo13-vita.elf")
    if not all((result / name).is_file() for name in required):
        raise ValueError(f"{target} toolchain produced no complete package/ELF. Build log: {log}")
    return result


def write_checksums(directory):
    files = sorted(p for p in directory.rglob("*") if p.is_file() and p.name != "SHA256SUMS.txt")
    lines = []
    for path in files:
        digest = hashlib.sha256()
        with path.open("rb") as stream:
            for chunk in iter(lambda: stream.read(1024 * 1024), b""):
                digest.update(chunk)
        lines.append(digest.hexdigest() + "  " + path.relative_to(directory).as_posix())
    (directory / "SHA256SUMS.txt").write_text("\n".join(lines) + "\n", encoding="utf-8")


def parser():
    value = argparse.ArgumentParser(description=__doc__, epilog=(
        "Requires Python 3.8+, Git, and a running Docker Engine/Desktop with Linux containers. "
        "SDKs and pinned build dependencies are downloaded automatically. Dreamcast packages contain your game data; Vita VPKs are ROM-free."))
    value.add_argument("--version", action="version", version=f"Golgo 13 console builder {BUILDER_VERSION} ({DEFAULT_REF})")
    value.add_argument("--rom", help="Unmodified North American .nes ROM (required for Dreamcast; optional external Vita file)")
    value.add_argument("--ips", help="Optional supported patch (embedded on Dreamcast; external file on Vita). Requires --rom to validate.")
    value.add_argument("--dreamcast", action="append_const", const="dreamcast", dest="targets", help="Build a Dreamcast CDI")
    value.add_argument("--vita", action="append_const", const="vita", dest="targets", help="Build a PS Vita VPK")
    value.add_argument("--ref", default=DEFAULT_REF, help="Source branch/tag/commit (release builders pin a commit)")
    value.add_argument("--repository", default=DEFAULT_REPOSITORY, help="Source repository (default: project GitHub URL)")
    value.add_argument("--work-dir", default=str(Path(os.environ.get("XDG_CACHE_HOME", Path.home() / ".cache")) / "golgo13-console"), help="Cache/workspace directory")
    value.add_argument("--output", default="console-builds", help="Output directory (default: ./console-builds)")
    value.add_argument("--jobs", type=int, default=4, help="Parallel compile jobs (default: 4)")
    return value


def main(argv=None):
    cli = parser()
    args = cli.parse_args(argv)
    if not args.targets:
        cli.error("select at least one console: --dreamcast and/or --vita")
    if "dreamcast" in args.targets and not args.rom:
        cli.error("--rom is required for Dreamcast; Vita can be built without game data")
    if args.ips and not args.rom:
        cli.error("--ips requires --rom to validate the patch; Vita users can also copy decensor.ips directly to ux0")
    if args.jobs < 1:
        cli.error("--jobs must be positive")
    if sys.version_info < (3, 8):
        cli.error("Python 3.8 or newer is required")
    if not sys.platform.startswith("linux"):
        cli.error("run this builder in Linux or WSL, not native Windows/macOS")
    workspace = None
    try:
        rom = load_rom(input_path(args.rom)) if args.rom else None
        patch = load_patch(input_path(args.ips), rom) if args.ips else None
        for tool in ("git", "docker"):
            if not shutil.which(tool):
                raise ValueError(f"Missing '{tool}'. Install Git and Docker, then rerun the builder.")
        print("Checking Docker...", flush=True)
        try:
            engine = subprocess.check_output(["docker", "info", "--format", "{{.OSType}}"], text=True, timeout=30).strip()
        except subprocess.TimeoutExpired:
            raise ValueError("Docker did not respond within 30 seconds. Start/resume Docker and check WSL integration.") from None
        if engine != "linux":
            raise ValueError("Docker must use Linux containers; enable WSL integration in Docker Desktop when needed.")
        work = input_path(args.work_dir)
        # Docker -v reserves ':' as its source/destination separator.
        if ":" in str(work):
            raise ValueError("--work-dir cannot contain ':' in a Linux path; use /mnt/c/... in WSL.")
        work.mkdir(parents=True, exist_ok=True)
        workspace = Path(tempfile.mkdtemp(prefix="run-", dir=work))
        print(f"Working directory: {workspace}", flush=True)
        source = workspace / "source"
        revision = checkout(args.repository, args.ref, source, args.targets)
        print(f"Source commit: {revision}", flush=True)
        if "dreamcast" in args.targets:
            assets = source / "assets"
            assets.mkdir(exist_ok=True)
            (assets / "prg.bin").write_bytes(rom[16:16 + BANK_SIZE])
            (assets / "chr.bin").write_bytes(rom[16 + BANK_SIZE:])
            if patch is not None:
                (assets / "decensor.ips").write_bytes(patch)
        cache = work / "dependencies"
        cache.mkdir(exist_ok=True)
        output = input_path(args.output)
        output.mkdir(parents=True, exist_ok=True)
        for target in dict.fromkeys(args.targets):
            built = build_console(target, source, cache, args.jobs, patch is not None, workspace / f"{target}-build.log")
            destination = Path(tempfile.mkdtemp(prefix=f"{target}-{revision[:12]}-", dir=output))
            shutil.copytree(built, destination, dirs_exist_ok=True)
            if target == "vita" and rom is not None:
                # Convenience copies for VitaShell/FTP, separate from the VPK.
                external = destination / "ux0/data/Golgo13Recomp"
                external.mkdir(parents=True, exist_ok=True)
                (external / "golgo13tse.nes").write_bytes(rom)
                if patch is not None:
                    (external / "decensor.ips").write_bytes(patch)
            for name in ("LICENSE", "THIRD_PARTY_NOTICES.md"):
                shutil.copy2(source / name, destination / name)
            info = (f"Builder: {BUILDER_VERSION}\nSource commit: {revision}\nTarget: {target}\n"
                    f"Toolchain: {TOOLCHAINS[target]}\n"
                    f"Game data in package: {'yes' if target == 'dreamcast' else 'no (external ux0 files)'}\n"
                    f"Decensor IPS supplied: {'yes' if patch is not None else 'no'}\n")
            if rom is not None:
                info += f"Normalized ROM SHA256: {hashlib.sha256(rom).hexdigest()}\n"
            (destination / "BUILD-INFO.txt").write_text(info, encoding="utf-8")
            write_checksums(destination)
            print(f"\n{target} output: {destination}\nBuild logs/source: {workspace}", flush=True)
        return 0
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        print(f"Console build failed: {error}", file=sys.stderr)
        if workspace:
            print(f"Working files retained at: {workspace}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())

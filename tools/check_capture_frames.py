"""Compare native interrupt sequences from annotated FCEUX CPU/WRAM snapshots.

Only test-fixture data is exported. This does not restore FCEUX hardware,
run its emulator, or change the supplied saves. Python is a host test tool;
the semantic library and its fixture reader remain standard C++17.
"""

import argparse
from pathlib import Path
import struct
import subprocess
import tempfile

from inspect_fceux_saves import read_chunks


def write_apu_contexts(root: Path, output: Path, capture=None, append=False) -> None:
    paths = sorted(root.glob("*.fcs"))
    if capture: paths = [p for p in paths if capture.casefold() in p.name.casefold()]
    if not paths: raise ValueError("no APU captures selected")
    with output.open("ab" if append else "wb") as stream:
        stream.write(b"G13APU1\0" + struct.pack("<I", len(paths)))
        for path in paths:
            chunks = read_chunks(path)
            registers, enabled = chunks[(5,b"PSG\0")], chunks[(5,b"ENCH")]
            if len(registers) != 16 or len(enabled) != 1:
                raise ValueError(f"unexpected APU chunks: {path}")
            name = path.name.encode("utf-8")
            stream.write(struct.pack("<H",len(name)) + name + enabled + registers)


def write_frames(root: Path, output: Path, ppu: bool = False, capture=None) -> None:
    paths = sorted(root.glob("*.fcs"))
    if capture is not None:
        paths = [path for path in paths if capture.casefold() in path.name.casefold()]
    if not paths:
        raise ValueError(f"no FCEUX captures in {root}")
    with output.open("wb") as stream:
        stream.write(b"G13PPU1\0" if ppu else b"G13CAP1\0")
        stream.write(struct.pack("<I", len(paths)))
        for path in paths:
            chunks = read_chunks(path)
            ram, wram = chunks[(1, b"RAM\0")], chunks[(16, b"WRAM")]
            x, mapper = chunks[(1, b"X\0\0\0")], chunks[(16, b"DREG")]
            if len(ram) != 2048 or len(wram) != 8192 or len(x) != 1 or len(mapper) != 4:
                raise ValueError(f"unexpected fixture chunk sizes: {path}")
            name = path.name.encode("utf-8")
            stream.write(struct.pack("<H", len(name)))
            stream.write(name)
            stream.write(x)
            stream.write(bytes((mapper[3] & 15,)))
            stream.write(ram)
            stream.write(wram)
            if ppu:
                stream.write(mapper)
                for name, size in ((b"NTAR", 2048), (b"PRAM", 32),
                                   (b"SPRA", 256), (b"PPUR", 4),
                                   (b"RADD", 2), (b"TADD", 2),
                                   (b"VTGL", 1), (b"XOFF", 1), (b"VBUF", 1)):
                    data = chunks[(3, name)]
                    if len(data) != size:
                        raise ValueError(f"unexpected PPU chunk {name!r}: {path}")
                    stream.write(data)
                if chunks[(16, b"BFFR")] != b"\0" or chunks[(16, b"BFRS")] != b"\0":
                    raise ValueError(f"partial MMC1 transfer is outside this fixture format: {path}")


def main() -> None:
    root = Path(__file__).resolve().parents[1]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--runner", required=True, type=Path)
    parser.add_argument("--rom", type=Path, default=root / "golgo13tse.nes")
    parser.add_argument("--saves", type=Path, default=root / "golgo_saves")
    parser.add_argument("--ppu", action="store_true", help="include captured PPU/mapper data in the fixture")
    parser.add_argument("--ppu-memory", action="store_true",
                        help="compare production PPU memory with captured mapper/video storage")
    parser.add_argument("--ppu-registers", action="store_true",
                        help="compare settled native PPU register operations from captured state")
    parser.add_argument("--ppu-fetch", action="store_true",
                        help="compare background fetch datapaths under a controlled raster from captured storage")
    parser.add_argument("--ppu-sprites", action="store_true",
                        help="compare sprite/background datapaths under a controlled raster from captured storage")
    parser.add_argument("--ppu-data-port", action="store_true",
                        help="compare timed data-port stages and background fetches from captured storage")
    parser.add_argument("--ppu-clock", action="store_true",
                        help="compare complete native PPU clocks and timed register handlers from captured video storage")
    parser.add_argument("--apu", action="store_true", help="compare stock APU evolution from captured PSG register contexts")
    parser.add_argument("--machine", action="store_true",
                        help="compare complete CPU bus/DMA cycles from captured memory/video and controlled APU contexts")
    parser.add_argument("--capture", help="optional filename substring for an exploratory subset")
    parser.add_argument("--ticks", type=int, help="interrupts per PPU sequence (default 64)")
    parser.add_argument("--pattern", choices=("cycle", "advance"), default="cycle",
                        help="cycle directions or hold right while pulsing A/B")
    args = parser.parse_args()
    if args.machine:
        if args.apu or args.ppu or args.ppu_memory or args.ppu_registers or args.ppu_fetch or args.ppu_sprites or args.ppu_data_port or args.ppu_clock or args.ticks is not None or args.pattern != "cycle":
            parser.error("--machine cannot be combined with device modes/--ticks/--pattern")
        with tempfile.TemporaryDirectory(prefix="golgo-machine-contexts-") as directory:
            fixture = Path(directory) / "machine.bin"
            write_frames(args.saves, fixture, True, args.capture)
            write_apu_contexts(args.saves, fixture, args.capture, append=True)
            subprocess.run([str(args.runner.resolve()),str(args.rom.resolve()),
                            "--native-machine-captures",str(fixture)],check=True)
        return
    if args.apu:
        if args.ppu or args.ppu_memory or args.ppu_registers or args.ppu_fetch or args.ppu_sprites or args.ppu_data_port or args.ppu_clock or args.ticks is not None or args.pattern != "cycle":
            parser.error("--apu cannot be combined with PPU modes/--ticks/--pattern")
        with tempfile.TemporaryDirectory(prefix="golgo-apu-contexts-") as directory:
            fixture = Path(directory) / "apu.bin"
            write_apu_contexts(args.saves, fixture, args.capture)
            subprocess.run([str(args.runner.resolve()),str(args.rom.resolve()),"--native-apu-captures",str(fixture)],check=True)
        return
    if args.ppu_clock and (args.ppu or args.ppu_memory or args.ppu_registers or args.ppu_fetch or args.ppu_sprites or args.ppu_data_port or args.ticks is not None or args.pattern != "cycle"):
        parser.error("--ppu-clock cannot be combined with other PPU modes/--ticks/--pattern")
    if args.ppu_data_port and (args.ppu or args.ppu_memory or args.ppu_registers or args.ppu_fetch or args.ppu_sprites or args.ticks is not None or args.pattern != "cycle"):
        parser.error("--ppu-data-port cannot be combined with other PPU modes/--ticks/--pattern")
    if args.ppu_sprites and (args.ppu or args.ppu_memory or args.ppu_registers or args.ppu_fetch or args.ticks is not None or args.pattern != "cycle"):
        parser.error("--ppu-sprites cannot be combined with other PPU modes/--ticks/--pattern")
    if args.ppu_fetch and (args.ppu or args.ppu_memory or args.ppu_registers or args.ticks is not None or args.pattern != "cycle"):
        parser.error("--ppu-fetch cannot be combined with other PPU modes/--ticks/--pattern")
    if args.ppu_registers and (args.ppu or args.ppu_memory or args.ticks is not None or args.pattern != "cycle"):
        parser.error("--ppu-registers cannot be combined with --ppu/--ppu-memory/--ticks/--pattern")
    if args.ppu_memory and (args.ppu or args.ticks is not None or args.pattern != "cycle"):
        parser.error("--ppu-memory cannot be combined with --ppu/--ticks/--pattern")
    if (args.ticks is not None or args.pattern != "cycle") and not args.ppu:
        parser.error("--ticks/--pattern require --ppu")
    if args.ticks is not None and not 1 <= args.ticks <= 16384:
        parser.error("--ticks must be between 1 and 16384")
    with tempfile.TemporaryDirectory(prefix="golgo-semantic-captures-") as directory:
        fixture = Path(directory) / "frames.bin"
        write_frames(args.saves, fixture, args.ppu or args.ppu_memory or args.ppu_registers or args.ppu_fetch or args.ppu_sprites or args.ppu_data_port or args.ppu_clock, args.capture)
        command = [str(args.runner.resolve()), str(args.rom.resolve()),
                   "--native-ppu-clock-captures" if args.ppu_clock else
                   "--native-ppu-data-port-captures" if args.ppu_data_port else
                   "--native-ppu-sprite-captures" if args.ppu_sprites else
                   "--native-ppu-fetch-captures" if args.ppu_fetch else
                   "--native-ppu-register-captures" if args.ppu_registers else
                   "--native-ppu-memory-captures" if args.ppu_memory else
                   "--capture-ppu" if args.ppu else "--capture-frames", str(fixture)]
        if args.ppu:
            command += [str(args.ticks if args.ticks is not None else 64), args.pattern]
        subprocess.run(command, check=True)


if __name__ == "__main__":
    main()

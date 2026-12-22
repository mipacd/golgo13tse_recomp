#!/usr/bin/env python3
"""Extract every iNES PRG/CHR byte and render the CHR tiles as inspectable PNGs."""
from pathlib import Path
import hashlib
import json
import struct
import sys
import zlib


def png(path, width, height, pixels):
    def chunk(tag, payload):
        return struct.pack('>I', len(payload)) + tag + payload + struct.pack('>I', zlib.crc32(tag + payload))
    raw = b''.join(b'\0' + pixels[y * width:(y + 1) * width] for y in range(height))
    path.write_bytes(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, 8, 0, 0, 0, 0)) + chunk(b'IDAT', zlib.compress(raw, 9)) + chunk(b'IEND', b''))


def main():
    source = Path(sys.argv[1] if len(sys.argv) > 1 else 'golgo13tse.nes')
    out = Path(sys.argv[2] if len(sys.argv) > 2 else 'assets')
    rom = source.read_bytes()
    if len(rom) < 16 or rom[:4] != b'NES\x1a':
        raise SystemExit('not an iNES cartridge')
    if rom[6] & 4:
        raise SystemExit('trainer cartridges are not supported')
    mapper = (rom[6] >> 4) | (rom[7] & 0xf0)
    prg_size, chr_size = rom[4] * 16384, rom[5] * 8192
    if mapper != 1 or len(rom) != 16 + prg_size + chr_size:
        raise SystemExit('expected a complete mapper 1 ROM without trailing data')
    out.mkdir(parents=True, exist_ok=True)
    prg = rom[16:16 + prg_size]
    chr_data = rom[16 + prg_size:]
    (out / 'prg.bin').write_bytes(prg)
    (out / 'chr.bin').write_bytes(chr_data)
    (out / 'header.bin').write_bytes(rom[:16])
    (out / 'prg_banks').mkdir(exist_ok=True)
    (out / 'chr_banks').mkdir(exist_ok=True)
    for i in range(len(prg) // 16384):
        (out / 'prg_banks' / f'{i:02d}.bin').write_bytes(prg[i * 16384:(i + 1) * 16384])
    for i in range(len(chr_data) // 4096):
        bank = chr_data[i * 4096:(i + 1) * 4096]
        (out / 'chr_banks' / f'{i:02d}.bin').write_bytes(bank)
        image = bytearray(128 * 128)
        for tile in range(256):
            tx, ty = tile % 16 * 8, tile // 16 * 8
            for y in range(8):
                lo, hi = bank[tile * 16 + y], bank[tile * 16 + y + 8]
                for x in range(8):
                    bit = 7 - x
                    image[(ty + y) * 128 + tx + x] = ((lo >> bit) & 1 | ((hi >> bit) & 1) << 1) * 85
        png(out / 'chr_banks' / f'{i:02d}.png', 128, 128, image)
    manifest = {
        'source': source.name, 'sha256': hashlib.sha256(rom).hexdigest(),
        'mapper': mapper, 'prg_bytes': prg_size, 'chr_bytes': chr_size,
        'prg_banks_16k': len(prg) // 16384, 'chr_banks_4k': len(chr_data) // 4096,
        'audio': 'NES APU sequences and any sound data reside in PRG banks; individual cues are not identified by this extractor.'
    }
    (out / 'manifest.json').write_text(json.dumps(manifest, indent=2) + '\n')
    print(json.dumps(manifest, indent=2))


if __name__ == '__main__':
    main()

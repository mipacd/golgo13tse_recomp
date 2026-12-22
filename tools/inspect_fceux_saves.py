"""Inspect CPU and PPU chunks in the annotated FCEUX .fcs snapshots.

This is an evidence reader, not a save-state loader. FCSX uses a 16-byte
header and a zlib stream with sections. All 22 supplied files contain an
8,192-byte named WRAM chunk in section 16, plus named CPU and PPU chunks.
"""

from pathlib import Path
import argparse
import hashlib
import json
import struct
import zlib


def read_chunks(path: Path) -> dict[tuple[int, bytes], bytes]:
    raw = path.read_bytes()
    if raw[:4] != b"FCSX":
        raise ValueError(f"{path}: missing FCSX header")
    expected = struct.unpack_from("<I", raw, 4)[0]
    stream = zlib.decompress(raw[16:])
    if len(stream) != expected:
        raise ValueError(f"{path}: uncompressed size mismatch")
    offset = 0
    chunks = {}
    while offset < len(stream):
        section = stream[offset]
        length = struct.unpack_from("<I", stream, offset + 1)[0]
        offset += 5
        end = offset + length
        if end > len(stream):
            raise ValueError(f"{path}: section exceeds stream")
        # Keep the section ID because names need not be globally unique.
        # Section 8 uses raw framing; these saves put named WRAM in section 16.
        if section != 8:
            while offset < end:
                if offset + 8 > end:
                    raise ValueError(f"{path}: truncated chunk header")
                name = stream[offset:offset + 4]
                size = struct.unpack_from("<I", stream, offset + 4)[0]
                offset += 8
                if offset + size > end:
                    raise ValueError(f"{path}: chunk exceeds section")
                data = stream[offset:offset + size]
                offset += size
                chunks[(section, name)] = data
        offset = end
    return chunks


def read_ram(path: Path) -> bytes:
    ram = read_chunks(path)[(1, b"RAM\0")]
    if len(ram) != 2048:
        raise ValueError(f"{path}: unexpected CPU RAM size")
    return ram


def cpu_registers(chunks: dict[tuple[int, bytes], bytes]) -> dict[str, str]:
    """Read named CPU members, independently of RAM and bank-local game state.

    X/Y are live across the idle loop; these observations must not become
    constants chosen from the filename or the current game mode.
    """
    result = {}
    for label, name, size in (("PC", b"PC\0\0", 2), ("A", b"A\0\0\0", 1),
                              ("X", b"X\0\0\0", 1), ("Y", b"Y\0\0\0", 1),
                              ("S", b"S\0\0\0", 1), ("P", b"P\0\0\0", 1)):
        value = chunks[(1, name)]
        if len(value) != size:
            raise ValueError(f"unexpected CPU {label} size")
        result[label] = f"{int.from_bytes(value, 'little'):0{size * 2}X}"
    return result


def ppu_layout(path: Path) -> dict:
    """Separate CPU DMA source bytes from saved hardware and decode tile roles.

    Masking attributes is a comparison view only: never change saved CPU RAM.
    PPUCTRL's base page is not a reconstruction of a raster-split screenshot.
    """
    chunks = read_chunks(path)
    required = ((1, b"RAM\0", 2048), (3, b"SPRA", 256),
                (3, b"PPUR", 4), (16, b"DREG", 4))
    for section, name, size in required:
        if len(chunks[(section, name)]) != size:
            raise ValueError(f"{path}: unexpected {name!r} size")
    ram, oam = chunks[(1, b"RAM\0")], chunks[(3, b"SPRA")]
    registers, mapper = chunks[(3, b"PPUR")], chunks[(16, b"DREG")]
    control = registers[0]
    source = ram[0x200:0x300]
    normalized = bytes(value & 0xE3 if index % 4 == 2 else value
                       for index, value in enumerate(source))
    raw_offsets = [i for i in range(256) if source[i] != oam[i]]
    remaining = [i for i in range(256) if normalized[i] != oam[i]]
    logical_page, mirroring = control & 3, mapper[0] & 3
    page_maps = ((0, 0, 0, 0), (1, 1, 1, 1),
                 (0, 1, 0, 1), (0, 0, 1, 1))
    chr_banks = ((mapper[1], mapper[2]) if mapper[0] & 0x10
                 else (mapper[1] & 0xFE, mapper[1] | 1))
    return {
        "filename": path.name,
        "sha256": hashlib.sha256(path.read_bytes()).hexdigest(),
        "ppuctrl_hex": f"{control:02X}",
        "ppumask_hex": f"{registers[1]:02X}",
        "sprite_height_pixels": 16 if control & 0x20 else 8,
        "sprite_pattern_selector": ("tile_index_bit_0" if control & 0x20
                                    else "ppuctrl_bit_3"),
        "pattern_table_chr_banks_hex": [f"{bank:02X}" for bank in chr_banks],
        "background_chr_bank_hex": f"{chr_banks[(control >> 4) & 1]:02X}",
        "mmc1_mirroring": ("single_lower", "single_upper",
                           "vertical", "horizontal")[mirroring],
        "ppuctrl_base_nametable_hex": f"{0x2000 + 0x400 * logical_page:04X}",
        "ppuctrl_base_physical_page": page_maps[mirroring][logical_page],
        "oam_raw_difference_count": len(raw_offsets),
        "oam_after_attribute_mask_difference_count": len(remaining),
        "oam_after_attribute_mask_differences_by_field": {
            field: sum(i % 4 == offset for i in remaining)
            for offset, field in enumerate(("y", "tile", "attributes", "x"))},
        "oam_remaining_offsets_hex": [f"{i:02X}" for i in remaining],
        "scope": "Saved instant only. Attribute mask applies to CPU comparison "
                 "view; original RAM is preserved. Base nametable selection "
                 "does not include scroll latches or subsequent raster writes."
    }


def compare_snapshots(first: Path, second: Path) -> None:
    left, right = read_chunks(first), read_chunks(second)
    for section, name in ((1, b"RAM\0"), (3, b"NTAR"),
                          (3, b"PRAM"), (3, b"SPRA"), (3, b"PPUR"),
                          (16, b"WRAM")):
        before, after = left[(section, name)], right[(section, name)]
        if len(before) != len(after):
            raise ValueError(f"{name!r}: unequal chunk lengths")
        changed = [index for index, pair in enumerate(zip(before, after))
                   if pair[0] != pair[1]]
        samples = " ".join(f"{index:04X}:{before[index]:02X}>{after[index]:02X}"
                           for index in changed[:12])
        label = name.rstrip(b"\0").decode("ascii")
        print(f"{label}: "
              f"{len(changed)}/{len(before)} bytes differ; {samples}")
        if name == b"NTAR":
            # FCEUX saves the two physical 1 KiB nametable pages here.
            # Keep them separate when a scene changes PPUCTRL's page select.
            counts = [sum(a != b for a, b in zip(before[start:start + 1024],
                                                  after[start:start + 1024]))
                      for start in (0, 1024)]
            print(f"NTAR pages: {counts[0]}/1024, {counts[1]}/1024 differ")


def cdl_inventory(root: Path) -> dict:
    """Count cumulative access flags using ROM file offsets, never CPU PCs."""
    rom = (root.parent / "golgo13tse.nes").read_bytes()
    if rom[:4] != b"NES\x1a":
        raise ValueError("missing iNES header")
    prg_size, chr_size = rom[4] * 16384, rom[5] * 8192
    paths = sorted(root.glob("*.cdl"))
    if len(paths) != 1:
        raise ValueError("expected exactly one CDL in golgo_saves")
    path = paths[0]
    mask = path.read_bytes()
    if len(mask) != prg_size + chr_size:
        raise ValueError("CDL length does not match ROM PRG + CHR sizes")

    def counts(data: bytes) -> dict:
        return {"bytes": len(data), "bit0": sum(bool(v & 1) for v in data),
                "bit1": sum(bool(v & 2) for v in data),
                "both": sum((v & 3) == 3 for v in data),
                "neither": sum((v & 3) == 0 for v in data)}

    return {"filename": path.name, "sha256": hashlib.sha256(mask).hexdigest(),
            "prg": counts(mask[:prg_size]), "chr": counts(mask[prg_size:]),
            "prg_16k_banks": [counts(mask[i:i + 16384])
                              for i in range(0, prg_size, 16384)],
            "chr_4k_banks": [counts(mask[i:i + 4096])
                             for i in range(prg_size, len(mask), 4096)]}


def room_record_report(root: Path) -> dict:
    """Compare retained bank-zero metadata without classifying the active mode.

    A numerically valid room index is only a candidate. The title save has
    room zero but no selected record; banked scenes retain earlier metadata.
    """
    cdl_inventory(root)
    rom = (root.parent / "golgo13tse.nes").read_bytes()
    mask = next(root.glob("*.cdl")).read_bytes()
    captures = []
    for path in sorted(root.glob("*.fcs")):
        ram = read_ram(path)
        saved_pointer = int.from_bytes(ram[0x2C:0x2E], "little")
        candidate = None
        # The 79 six-byte records occupy $8009-$81E2 in physical PRG bank 0.
        if ram[0x17] < 79:
            offset = 9 + 6 * ram[0x17]
            raw = rom[16 + offset:22 + offset]
            parameter = int.from_bytes(raw[:2], "little")
            size = 2 * ((raw[2] & 15) + 1)
            if not 0x8000 <= parameter <= 0xC000 - size:
                raise ValueError("room parameters outside bank-zero PRG window")
            flags = mask[parameter - 0x8000:parameter - 0x8000 + size]
            candidate = {
                "address_hex": f"{0x8000 + offset:04X}",
                "bytes_hex": raw.hex(" ").upper(),
                "record_cdl_hex": mask[offset:offset + 6].hex(" ").upper(),
                "parameter_address_hex": f"{parameter:04X}",
                "parameter_byte_count": size,
                "parameter_data_marked_bytes": sum(bool(f & 2) for f in flags),
                "dispatch_code_hex": f"{raw[2] >> 4:02X}",
                "option_nibbles_hex": [f"{raw[3] >> 4:02X}", f"{raw[3] & 15:02X}"],
                "chr_pair_hex": [f"{v & 31:02X}" for v in raw[4:6]],
                "saved_pointer_matches": saved_pointer == 0x8000 + offset,
                "saved_dispatch_matches": ram[0x13] == raw[2] >> 4,
                "saved_options_match": ram[0x111:0x113] == bytes((raw[3] >> 4, raw[3] & 15)),
                "saved_chr_shadows_match": ram[0xF9:0xFB] == bytes(v & 31 for v in raw[4:6]),
            }
        captures.append({
            "filename": path.name,
            "bank_phase_hex": [f"{ram[a]:02X}" for a in (0xFB, 0x14)],
            "active_room_hex": f"{ram[0x17]:02X}",
            "saved_record_pointer_hex": f"{saved_pointer:04X}",
            "saved_chr_shadows_hex": [f"{v:02X}" for v in ram[0xF9:0xFB]],
            "bank_zero_candidate": candidate,
        })
    return {"scope": "Candidate records are physical PRG bank zero, regardless of "
                     "the saved bank. Matches do not establish an active mode or "
                     "a transition history. CDL marks are cumulative.",
            "captures": captures}


def dispatch_cdl_report(root: Path) -> None:
    """Cross-reference bank-local ROM tables with captures and cumulative flags.

    Entry-byte marks are not call counts. Shared target addresses can mark
    several table slots without proving which slot was dispatched.
    """
    cdl_inventory(root)  # Validate the ROM header and CDL region lengths first.
    rom = (root.parent / "golgo13tse.nes").read_bytes()
    mask = next(root.glob("*.cdl")).read_bytes()
    captures = [read_ram(path) for path in sorted(root.glob("*.fcs"))]
    for bank, table, count in ((4, 0x80C5, 33), (5, 0x8061, 108)):
        targets = struct.unpack_from(
            "<" + "H" * count, rom, 16 + bank * 16384 + table - 0x8000)
        if any(not 0x8000 <= target < 0xC000 for target in targets):
            raise ValueError("dispatch target outside the selected PRG window")
        print(f"\n## PRG bank {bank}: ${table:04X}, {count} slots\n")
        print("| State | Target | Physical PRG offset | Entry CDL byte | Saves with bank shadow/state |")
        print("| --- | --- | --- | --- | ---: |")
        marked = 0
        for state, target in enumerate(targets):
            offset = bank * 16384 + target - 0x8000
            flag = mask[offset]
            marked += bool(flag & 1)
            saved = sum(ram[0xFB] == bank and ram[0x500] == state
                        for ram in captures)
            print(f"| `${state:02X}` | `${target:04X}` | `${offset:05X}` | "
                  f"`${flag:02X}` | {saved} |")
        print(f"\n{marked}/{count} slots have a code-marked entry byte; "
              f"{len(set(targets))} distinct target addresses. "
              "Offsets exclude the iNES header; CDL marks are cumulative, "
              "and saved indices do not prove an entry executed.\n")


def pan_zoom_report(root: Path) -> dict:
    """Retain live records without treating stale coordinates as visible objects."""
    cdl_inventory(root)  # Check physical PRG/CHR framing before indexing flags.
    rom = (root.parent / "golgo13tse.nes").read_bytes()
    mask = next(root.glob("*.cdl")).read_bytes()
    handlers = struct.unpack_from("<24H", rom, 16 + 0x4000 + 0xDCF)
    captures = []
    for path in sorted(root.glob("*.fcs")):
        ram = read_ram(path)
        if (ram[0xFB], ram[0x14]) != (2, 0x13):
            continue
        count = ram[0x301]
        if count > 15:
            raise ValueError(f"{path}: object count exceeds physical records")
        handler = int.from_bytes(ram[0x304:0x306], "little")
        captures.append({
            "filename": path.name,
            "sha256": hashlib.sha256(path.read_bytes()).hexdigest(),
            "room_hex": f"{ram[0x17]:02X}",
            "header_0300_0305_hex": ram[0x300:0x306].hex().upper(),
            "retained_handler_hex": f"{handler:04X}",
            "handler_table_slots_hex": [f"{i:02X}" for i, target in enumerate(handlers)
                                        if target == handler],
            "camera_0018_001A_hex": ram[0x18:0x1B].hex().upper(),
            "shot_0490_0494_hex": ram[0x490:0x495].hex().upper(),
            "objects": [{
                "slot": i, "cpu_address_hex": f"{0x310 + 16*i:04X}",
                "raw_hex": ram[0x310 + 16*i:0x320 + 16*i].hex().upper(),
                "type_hex": f"{ram[0x310 + 16*i]:02X}",
                "projection_bit_7": bool(ram[0x310 + 16*i] & 0x80),
                "screen_yx_hex": ram[0x311 + 16*i:0x313 + 16*i].hex().upper(),
                "world_page_x_y_hex": ram[0x319 + 16*i:0x31C + 16*i].hex().upper(),
            } for i in range(count)]})
    routines = []
    for bank, addresses in ((1, (0x8D00, 0x8D81, 0xAA03, 0xAF00, 0xB013, 0xB09C)),
                            (2, (0x8211, 0x837A, 0x83C7, 0x8882, 0x88AA, 0x8938))):
        for address in addresses:
            offset = bank * 0x4000 + address - 0x8000
            routines.append({"prg_16k_bank": bank, "cpu_address_hex": f"{address:04X}",
                             "physical_prg_offset_hex": f"{offset:05X}",
                             "entry_cdl_byte_hex": f"{mask[offset]:02X}"})
    return {"scope": "Saved instants, not transition traces. Retained handlers and coordinates "
                     "may be stale. CDL marks are cumulative, not per-capture attribution.",
            "captures": captures, "routine_entries": routines}


def side_scroll_report(root: Path) -> dict:
    """Expose live and retained object state without treating RAM as hardware OAM.

    Select by the captured bank/phase route, not the annotation's spelling.
    Bank six is the ROM source for the transient shared object pass even when
    the saved bank shadow is zero. No emulation or transition replay is done.
    """
    cdl_inventory(root)  # Validate ROM/CDL lengths before physical indexing.
    rom = (root.parent / "golgo13tse.nes").read_bytes()
    mask = next(root.glob("*.cdl")).read_bytes()

    def offset(bank: int, address: int) -> int:
        base = 0xC000 if bank == 7 else 0x8000
        if not base <= address < base + 0x4000:
            raise ValueError(f"bank {bank}: address outside CPU window")
        return bank * 0x4000 + address - base

    def word(bank: int, address: int) -> int:
        start = 16 + offset(bank, address)
        return int.from_bytes(rom[start:start + 2], "little")

    captures = []
    for path in sorted(root.glob("*.fcs")):
        chunks = read_chunks(path)
        ram = read_ram(path)
        if ram[0xFB] != 0 or ram[0x14] not in (3, 4, 5):
            continue
        count = ram[0x301]
        if count > 15:
            raise ValueError(f"{path}: object count exceeds ordinary record area")
        objects = []
        for slot in range(count):
            address = 0x310 + 16 * slot
            record = ram[address:address + 16]
            type_index = record[0] & 0x3F
            template = word(6, 0xA800 + type_index * 2)
            image = word(6, template + (record[5] & 0x1F) * 2)
            sprites = record[4] & 0x3F
            image_offset = offset(6, image)
            image_size = 2 + 4 * sprites
            if image_offset % 0x4000 + image_size > 0x4000:
                raise ValueError(f"{path}: image crosses ROM bank")
            oam_base = record[3] & 0xFC
            if oam_base + sprites * 4 > 256:
                raise ValueError(f"{path}: sprite allocation crosses OAM page")
            objects.append({
                "slot": slot, "cpu_address_hex": f"{address:04X}",
                "raw_hex": record.hex().upper(), "type_index_hex": f"{type_index:02X}",
                "handler_hex": f"{word(6, 0x82A3 + type_index * 2):04X}",
                "oam_allocation_byte_hex": f"{record[3]:02X}",
                "oam_base_hex": f"{oam_base:02X}", "sprite_count_low_six": sprites,
                "template_table_hex": f"{template:04X}", "image_hex": f"{image:04X}",
                "image_bytes_hex": rom[16 + image_offset:16 + image_offset + image_size].hex().upper(),
                "image_cdl_data_marked_bytes": sum(bool(v & 2) for v in mask[image_offset:image_offset + image_size]),
                "cpu_oam_hex": ram[0x200 + oam_base:0x200 + oam_base + sprites * 4].hex().upper(),
                "hardware_oam_hex": chunks[(3, b"SPRA")][oam_base:oam_base + sprites * 4].hex().upper(),
            })
        pair = 16 + offset(7, 0xC347 + ram[0x300] * 2)
        captures.append({
            "filename": path.name, "sha256": hashlib.sha256(path.read_bytes()).hexdigest(),
            "phase_hex": f"{ram[0x14]:02X}", "room_hex": f"{ram[0x17]:02X}",
            "room_dispatch_code_hex": f"{ram[0x13]:02X}",
            "object_header_hex": ram[0x300:0x306].hex().upper(),
            "active_object_count": count, "rotating_scan_start": ram[0x303],
            "retained_handler_hex": f"{int.from_bytes(ram[0x304:0x306], 'little'):04X}",
            "oam_clear_start_and_length_hex": rom[pair:pair + 2].hex().upper(),
            "objects": objects,
        })
    return {"scope": "Saved instants, not transition traces. Only active records are decoded. "
                     "Handler pointers can be stale; CPU OAM and hardware OAM are separate. "
                     "ROM image lookup uses physical PRG bank six, not the captured bank shadow. "
                     "CDL data marks are cumulative, not per-capture attribution.",
            "captures": captures}


def maze_graphics_report(root: Path) -> dict:
    """Resolve live maze records to images, without updating the saved state.

    Only admitted shared-renderer records are compared with OAM. Inactive
    records and zero-allocation objects must not manufacture sprite evidence.
    This static comparison does not simulate scratch aliases or a whole frame.
    """
    cdl = cdl_inventory(root)
    rom = (root.parent / "golgo13tse.nes").read_bytes()
    mask = next(root.glob("*.cdl")).read_bytes()

    def source(address: int, size: int) -> dict:
        if not (0x8000 <= address < address + size <= 0xC000):
            raise ValueError("captured maze graphic source outside bank four")
        offset = 4 * 0x4000 + address - 0x8000
        return {"cpu_address_hex": f"{address:04X}",
                "physical_prg_offset_hex": f"{offset:05X}",
                "bytes_hex": rom[16 + offset:16 + offset + size].hex(" ").upper(),
                "cdl_flags_hex": mask[offset:offset + size].hex(" ").upper()}

    def data(address: int, size: int) -> bytes:
        return bytes.fromhex(source(address, size)["bytes_hex"])

    captures = []
    for path in sorted(root.glob("*.fcs")):
        chunks = read_chunks(path)
        ram = chunks[(1, b"RAM\0")]
        if ram[0xFB] != 4:
            continue
        count = ram[0x301]
        if count > 15:
            raise ValueError(f"{path}: active records exceed object page")
        records = []
        for index in range(count):
            base = 0x310 + 16 * index
            record = ram[base:base + 16]
            table = 0xB580 + 2 * (record[0] & 0x3F)
            image_list = int.from_bytes(data(table, 2), "little")
            entry = image_list + 2 * (record[5] & 0x1F)
            image = int.from_bytes(data(entry, 2), "little")
            header = data(image, 2)
            admitted = bool(record[0] & 0x80 and record[3])
            result = {"record_address_hex": f"{base:04X}",
                      "record_hex": record.hex(" ").upper(),
                      "type_table_entry": source(table, 2),
                      "image_list_address_hex": f"{image_list:04X}",
                      "variant_entry": source(entry, 2),
                      "image_header": source(image, 2),
                      "saved_count_matches_header": record[4] == header[0],
                      "saved_extent_matches_header": record[15] == header[1],
                      "shared_renderer_admitted": admitted,
                      "oam_comparison": None}
            if admitted:
                # Nonzero flags with a zero low-six-bit count mean 256 visits.
                visits = ((record[4] & 0x3F) or 256) if record[4] else 0
                start = record[3] & 0xFC
                if start + 4 * visits > 256:
                    raise ValueError("capture requires OAM spill simulation")
                components = data(image + 2, 4 * visits) if visits else b""
                expected = []
                for offset in range(0, len(components), 4):
                    dy, tile, attributes, dx = components[offset:offset + 4]
                    y_sum = record[1] + dy
                    y = y_sum & 255
                    x = (record[2] + dx + (y_sum > 255)) & 255
                    # These captures have no clipped components. Reject such
                    # a fixture rather than invent retained tile/X bytes.
                    if (((record[1] ^ dy) & (record[1] ^ y) & 0x80) or
                            ((record[2] ^ dx) & (record[2] ^ x) & 0x80)):
                        raise ValueError("capture requires clipped-sprite simulation")
                    expected.extend((y, tile, attributes, x))
                cpu = ram[0x200 + start:0x200 + start + len(expected)]
                hardware = chunks[(3, b"SPRA")][start:start + len(expected)]
                result["oam_comparison"] = {
                    "component_source": source(image + 2, len(components)) if visits else None,
                    "sprite_visits": visits, "oam_offset_hex": f"{start:02X}",
                    "expected_hex": bytes(expected).hex(" ").upper(),
                    "cpu_hex": cpu.hex(" ").upper(),
                    "hardware_hex": hardware.hex(" ").upper(),
                    "cpu_differing_bytes": sum(a != b for a, b in zip(expected, cpu)),
                    "hardware_differing_bytes": sum(a != b for a, b in zip(expected, hardware))}
            records.append(result)
        captures.append({"filename": path.name,
                         "sha256": hashlib.sha256(path.read_bytes()).hexdigest(),
                         "object_page_header_hex": ram[0x300:0x310].hex(" ").upper(),
                         "active_object_count": count, "records": records})
    return {"schema_version": 1,
            "rom_sha256": hashlib.sha256(rom).hexdigest(),
            "cdl_sha256": cdl["sha256"],
            "scope": "Static bank-four image lookup for seven captured maze views. "
                     "Renderer variants use low five bits; selector $8F71 uses a "
                     "different full-byte doubled index. Skipped records have no "
                     "OAM comparison. CDL is cumulative, not capture-specific.",
            "captures": captures}


def audio_report(root: Path) -> dict:
    """Decode retained driver RAM independently of the captured PRG bank.

    Voice stream addresses belong to physical bank five, even when the
    scene's $FB shadow selects another bank. Inactive records are retained
    as raw bytes, but are not interpreted as live stream pointers.
    """
    cdl = cdl_inventory(root)  # Validate ROM/CDL framing before physical indexing.
    rom = (root.parent / "golgo13tse.nes").read_bytes()
    mask = next(root.glob("*.cdl")).read_bytes()
    captures = []
    for path in sorted(root.glob("*.fcs")):
        chunks = read_chunks(path)
        ram = read_ram(path)
        voices = []
        for index in range(8):
            base = 0x700 + 24 * index
            record = ram[base:base + 24]
            voice = {"index": index, "cpu_address_hex": f"{base:04X}",
                     "raw_hex": record.hex().upper(),
                     "active": bool(record[0] & 1)}
            if voice["active"]:
                pointer = int.from_bytes(record[3:5], "little")
                stack = int.from_bytes(record[11:13], "little")
                stream = None
                if 0x8000 <= pointer < 0xC000:
                    offset = 5 * 0x4000 + pointer - 0x8000
                    stream = {"physical_prg_offset_hex": f"{offset:05X}",
                              "rom_byte_hex": f"{rom[16 + offset]:02X}",
                              "cdl_flags_hex": f"{mask[offset]:02X}"}
                voice.update({
                    "stream_pointer_hex": f"{pointer:04X}",
                    "duration_hex": f"{record[1]:02X}",
                    "duration_reload_hex": f"{record[2]:02X}",
                    "envelope_pointer_hex": f"{int.from_bytes(record[5:7], 'little'):04X}",
                    "call_stack_pointer_hex": f"{stack:04X}",
                    "stack_displacement_from_voice_base": stack - (0x7C0 + 8 * index),
                    "bank_five_stream_byte": stream})
            voices.append(voice)
        enabled = ram[0xF5]
        captures.append({
            "filename": path.name,
            "sha256": hashlib.sha256(path.read_bytes()).hexdigest(),
            "scene_prg_shadow_hex": f"{ram[0xFB]:02X}",
            "queue_count": ram[0x6E0],
            "queue_storage_hex": ram[0x6E1:0x700].hex().upper(),
            "driver_voice_enable_mask_hex": f"{enabled:02X}",
            "driver_derived_apu_channel_mask_hex": f"{(enabled | (enabled >> 4)) & 15:02X}",
            "saved_apu_ench_hex": chunks[(5, b"ENCH")].hex().upper(),
            "driver_apu_shadows_hex": ram[0x6D0:0x6E0].hex().upper(),
            "saved_apu_psg_hex": chunks[(5, b"PSG\0")].hex().upper(),
            "call_stack_raw_hex": ram[0x7C0:0x800].hex().upper(),
            "voices": voices})
    return {"schema_version": 1,
            "rom_sha256": hashlib.sha256(rom).hexdigest(),
            "cdl_sha256": cdl["sha256"],
            "scope": "Saved instants only. Active means voice byte zero bit zero. "
                     "Stream bytes use physical PRG bank five, not the scene bank. "
                     "A stream cursor need not point to an opcode boundary. CDL "
                     "flags are cumulative; they cannot attribute playback to a save. "
                     "APU chunks and driver shadows are distinct observations.",
            "captures": captures}


def maze_lookup_report(root: Path) -> dict:
    """Compare saved maze coordinates with ROM tables, without running a frame.

    Cell-map offsets are row-major; sorted event keys pack X into the high
    nibble. Lookup results are candidates for a rebuild, not live objects.
    """
    cdl = cdl_inventory(root)
    rom = (root.parent / "golgo13tse.nes").read_bytes()
    mask = next(root.glob("*.cdl")).read_bytes()

    def physical(address: int) -> int:
        if not 0x8000 <= address < 0xC000:
            raise ValueError(f"maze table read outside bank four: {address:04X}")
        return 0x10000 + address - 0x8000

    def byte(address: int) -> int:
        return rom[16 + physical(address)]

    def word(address: int) -> int:
        return byte(address) | byte(address + 1) << 8

    def table(base: int, selector: int) -> dict:
        pointers = [word(base + 0x24 * column + 2 * selector)
                    for column in range(3)]
        entries = []
        previous = -1
        for index in range(256):
            key = byte(pointers[0] + index)
            if key == 0xFF:
                return {"pointers_hex": [f"{p:04X}" for p in pointers],
                        "sentinel_index": index, "entries": entries}
            if key < previous:
                raise ValueError("maze cell list is not sorted")
            previous = key
            entries.append({
                "index_hex": f"{index:02X}", "cell_key_hex": f"{key:02X}",
                "facing_hex": f"{byte(pointers[1] + index):02X}",
                "payload_hex": f"{byte(pointers[2] + index):02X}",
                "cdl_hex": [f"{mask[physical(p + index)]:02X}"
                            for p in pointers]})
        raise ValueError("maze cell list has no FF sentinel within 256 bytes")

    def match(entries: list, key: int, facing: int, wildcard: bool):
        for entry in entries:
            required = int(entry["facing_hex"], 16)
            if int(entry["cell_key_hex"], 16) == key and (
                    required == facing or (wildcard and required & 0x80)):
                return entry
        return None

    selectors, captures = {}, []
    for path in sorted(root.glob("*.fcs")):
        ram = read_ram(path)
        if ram[0xFB] != 4:
            continue
        selector = ram[0x501]
        if selector >= 18:
            raise ValueError(f"{path}: invalid maze selector")
        selector_key = f"{selector:02X}"
        if selector_key not in selectors:
            selectors[selector_key] = {
                "objects": table(0x86DF, selector),
                "room_events": table(0x976E, selector)}
        tables = selectors[selector_key]
        x, y, facing = ram[0x518:0x51B]
        width, height = ram[0x516:0x518]
        if not (x < width and y < height and facing < 4):
            raise ValueError(f"{path}: invalid maze coordinates/facing")
        map_pointer = int.from_bytes(ram[0x514:0x516], "little")
        linear_offset = y * width + x
        key = ((x << 4) | y) & 0xFF
        address = map_pointer + linear_offset
        descriptor = bytes(byte(0x91CB + 4 * selector + i) for i in range(4))
        captures.append({
            "filename": path.name,
            "sha256": hashlib.sha256(path.read_bytes()).hexdigest(),
            "selector_hex": selector_key, "grid_xy": [x, y],
            "facing_hex": f"{facing:02X}", "frame_index_hex": f"{ram[0x500]:02X}",
            "descriptor_matches_rom": ram[0x514:0x518] == descriptor,
            "map_pointer_hex": f"{map_pointer:04X}",
            "map_linear_offset_hex": f"{linear_offset:02X}",
            "map_cell_address_hex": f"{address:04X}",
            "map_cell_byte_hex": f"{byte(address):02X}",
            "map_cell_cdl_hex": f"{mask[physical(address)]:02X}",
            "event_cell_key_hex": f"{key:02X}",
            "object_lookup_match": match(tables["objects"]["entries"], key, facing, True),
            "room_event_lookup_match": match(tables["room_events"]["entries"], key, facing, False),
            "room_event_default_action_hex": f"{facing + 1:02X}",
            "saved_pointer_scratch_hex": ram[0x60:0x66].hex().upper(),
            "active_object_count": ram[0x301],
            "object_spawn_lookup_enabled": ram[0x301] == 0,
            "first_record_hex": ram[0x310:0x320].hex().upper()})
    return {"scope": "Offline table lookups, not an observed transition. Object facing "
                     "bit 7 permits any direction; room events require exact facing. "
                     "Default action applies only when no room event matches. "
                     "Saved pointer scratch and inactive records can be stale. "
                     "CDL flags are cumulative, not specific to a capture.",
            "rom_sha256": hashlib.sha256(rom).hexdigest(),
            "cdl": cdl, "selector_tables": selectors, "captures": captures}


def encounter_object_report(root: Path) -> dict:
    """Compare selected script records with the separately retained live visual.

    A next-record wait can select a new program before installing its glyphs
    or visual descriptor. Report both states rather than correcting the save.
    """
    cdl = cdl_inventory(root)
    rom = (root.parent / "golgo13tse.nes").read_bytes()
    mask = next(root.glob("*.cdl")).read_bytes()

    def rom_bytes(address: int, size: int) -> bytes:
        if not 0x8000 <= address <= 0xC000 - size:
            raise ValueError("encounter data outside bank-three PRG window")
        offset = 3 * 16384 + address - 0x8000
        return rom[16 + offset:16 + offset + size]

    def record_at(address: int) -> dict:
        raw = rom_bytes(address, 5)
        offset = 3 * 16384 + address - 0x8000
        return {"address_hex": f"{address:04X}",
                "raw_hex": raw.hex(" ").upper(),
                "program_address_hex": f"{int.from_bytes(raw[:2], 'little'):04X}",
                "glyph_tile_hex": f"{raw[2]:02X}",
                "glyph_attributes_hex": f"{raw[3]:02X}",
                "visual_selector_hex": f"{raw[4]:02X}",
                "selected_visual_hex": f"{0x9A2A + ((12 * raw[4]) & 255):04X}",
                "cdl_hex": mask[offset:offset + 5].hex(" ").upper()}

    captures = []
    for path in sorted(root.glob("*.fcs")):
        chunks = read_chunks(path)
        ram = read_ram(path)
        # Bank, route, and frame stage establish the owner of reused RAM.
        if (ram[0xFB], ram[0x402], ram[0x410]) != (3, 2, 4):
            continue
        def word(address: int) -> int:
            return int.from_bytes(ram[address:address + 2], "little")
        object_address = word(0x5C)
        if not 0x200 <= object_address <= 0x2D0:
            raise ValueError(f"{path}: encounter block outside CPU OAM page")
        source = ram[object_address:object_address + 48]
        hardware = chunks[(3, b"SPRA")][object_address - 0x200:object_address - 0x200 + 48]
        current_address, base = word(0x6C), word(0x6A)
        current = record_at(current_address)
        displacement = current_address - base
        index = displacement // 5 if displacement >= 0 and displacement % 5 == 0 else None
        previous = record_at(current_address - 5) if index is not None and index > 0 else None

        def glyph_style_matches(record: dict) -> bool:
            tile = int(record["glyph_tile_hex"], 16)
            attributes = int(record["glyph_attributes_hex"], 16)
            return all(source[4 * (3 + i) + 1] == (tile + 2 * i) & 255
                       and source[4 * (3 + i) + 2] == attributes for i in range(8))

        cached = word(0x70)
        table_list = int.from_bytes(rom_bytes(0x95C4 + ((ram[0x400] << 1) & 255), 2), "little")
        captures.append({
            "filename": path.name,
            "sha256": hashlib.sha256(path.read_bytes()).hexdigest(),
            "script_id_hex": f"{ram[0x400]:02X}",
            "list_base_hex": f"{base:04X}",
            "list_base_matches_rom": table_list == base,
            "record_index": index,
            "current_record": current, "previous_record": previous,
            "program_pointer_matches_current_record": word(0x6E) == int(current["program_address_hex"], 16),
            "script_state_hex": f"{ram[0x418]:02X}",
            "cached_visual_hex": f"{cached:04X}",
            "cached_visual_bytes_hex": rom_bytes(cached, 12).hex(" ").upper(),
            "cached_visual_matches_current_selector": cached == int(current["selected_visual_hex"], 16),
            "glyph_style_matches_current_record": glyph_style_matches(current),
            "glyph_style_matches_previous_record": glyph_style_matches(previous) if previous else None,
            "object_address_hex": f"{object_address:04X}",
            "cpu_oam_equals_hardware_oam": source == hardware,
            "sprites": [{"slot": i,
                         "role": "animated" if i < 3 else "glyph" if i < 11 else "wait_marker",
                         "cpu_address_hex": f"{object_address + 4 * i:04X}",
                         "cpu_y_tile_attributes_x_hex": source[4 * i:4 * i + 4].hex(" ").upper(),
                         "hardware_y_tile_attributes_x_hex": hardware[4 * i:4 * i + 4].hex(" ").upper()}
                        for i in range(12)]})
    return {"scope": "Captured bank-three script instants, not transition traces. "
                     "Current record and cached visual are separate state. "
                     "Sprite roles come from ROM writes; CDL marks are cumulative. "
                     "This OAM comparison is limited to captured blocks within $0200-$02FF.",
            "rom_sha256": hashlib.sha256(rom).hexdigest(), "cdl_sha256": cdl["sha256"],
            "captures": captures}


def input_resource_report(root: Path) -> dict:
    """Retain sampled logical input separately from emulator input members.

    Resource words are binary little endian. Grenade and pickup meanings
    apply only to bank four; other routes reuse the same RAM addresses.
    """
    captures = []
    for path in sorted(root.glob("*.fcs")):
        chunks = read_chunks(path)
        ram = chunks[(1, b"RAM\0")]
        if len(ram) != 2048:
            raise ValueError(f"{path}: unexpected CPU RAM size")
        emulator_input = {}
        for name, size in ((b"JOYS", 4), (b"JYRB", 2), (b"LSTS", 1)):
            data = chunks[(4, name)]
            if len(data) != size:
                raise ValueError(f"{path}: unexpected {name!r} size")
            emulator_input[name.decode("ascii")] = data.hex().upper()
        maze = ram[0xFB] == 4
        captures.append({
            "filename": path.name,
            "sha256": hashlib.sha256(path.read_bytes()).hexdigest(),
            "saved_frame": int.from_bytes(chunks[(4, b"FRAM")], "little"),
            "bank_phase_hex": [f"{ram[a]:02X}" for a in (0xFB, 0x14)],
            "logical_input_010b_010d_hex": ram[0x10B:0x10E].hex().upper(),
            "emulator_input_chunks_hex": emulator_input,
            "health_0038_0039_hex": ram[0x38:0x3A].hex().upper(),
            "health_binary_value": int.from_bytes(ram[0x38:0x3A], "little"),
            "ammo_003a_003b_hex": ram[0x3A:0x3C].hex().upper(),
            "ammo_binary_value": int.from_bytes(ram[0x3A:0x3C], "little"),
            "maze_resources": ({
                "grenade_charges_051f": ram[0x51F],
                "ammo_pickup_mask_051b_hex": f"{ram[0x51B]:02X}",
                "health_pickup_mask_051d_hex": f"{ram[0x51D]:02X}"}
                if maze else None)})
    return {"schema_version": 1,
            "scope": "Saved instants, not an input movie. Logical input is the "
                     "game's last retained poll. Emulator input chunks are raw "
                     "observations, not interchangeable logical button masks. "
                     "Resource values do not prove a previous action, clamp, "
                     "pickup or transition. Maze field names apply only in bank four.",
            "rom_sha256": hashlib.sha256(
                (root.parent / "golgo13tse.nes").read_bytes()).hexdigest(),
            "captures": captures}


def maze_input_report(root: Path) -> dict:
    """Separate retained input from counterfactual idle-A branch admission.

    This is an offline ROM/state cross-reference, not execution of a frame.
    The grenade loop's back edge does not execute TAX again; X stays fixed.
    """
    cdl_inventory(root)  # Validate the physical PRG/CHR layout first.
    rom = (root.parent / "golgo13tse.nes").read_bytes()
    mask = next(root.glob("*.cdl")).read_bytes()

    def span(bank: int, address: int, length: int) -> dict:
        physical = bank * 0x4000 + address - (0xC000 if bank == 7 else 0x8000)
        flags = mask[physical:physical + length]
        return {"prg_bank": bank, "cpu_address_hex": f"{address:04X}",
                "physical_prg_offset_hex": f"{physical:05X}",
                "rom_bytes_hex": rom[16 + physical:16 + physical + length].hex().upper(),
                "cdl_flags_hex": flags.hex().upper(),
                "code_marked_bytes": sum(bool(value & 1) for value in flags),
                "length": length}

    captures = []
    for path in sorted(root.glob("*.fcs")):
        ram = read_ram(path)
        if ram[0xFB] != 4:
            continue
        count, busy, first = ram[0x301], ram[0x6F], ram[0x319]
        offset = (count << 4) & 0xFF
        target = 0x309 + offset
        if busy:
            route = "busy_attack_input_not_idle"
        elif first & 0x40:
            route = ("begin_attack_animation" if ram[0x3A] | ram[0x3B]
                     else "return_no_ammunition")
        elif not first & 0x20:
            route = "return_no_first_record_action"
        elif not ram[0x51F]:
            route = "return_no_grenade_charges"
        elif ram[target] & 0x20:
            route = "mark_fixed_record_and_spend_grenade"
        elif offset == 0x10:
            route = "return_fixed_record_has_no_grenade_action"
        else:
            route = "fixed_x_loop_no_progress_in_unchanged_memory"
        captures.append({
            "filename": path.name,
            "sha256": hashlib.sha256(path.read_bytes()).hexdigest(),
            "newly_pressed_010d_hex": f"{ram[0x10D]:02X}",
            "animation_busy_006f": busy, "raw_object_count_0301": count,
            "first_record_action_0319_hex": f"{first:02X}",
            "header_action_0309_hex": f"{ram[0x309]:02X}",
            "grenade_target_address_hex": f"{target:04X}",
            "grenade_target_action_hex": f"{ram[target]:02X}",
            "grenade_charges_051f": ram[0x51F],
            "if_a_were_newly_pressed_using_saved_memory": route})
    return {"schema_version": 1,
            "scope": "Counterfactual branch admission is separate from retained input. "
                     "No frame or transition is executed. A nonprogressing grenade "
                     "loop assumes its target RAM is unchanged; this is not a claim "
                     "that a supplied capture hangs or that all asynchronous effects stop.",
            "rom_sha256": hashlib.sha256(rom).hexdigest(),
            "cdl_sha256": hashlib.sha256(mask).hexdigest(),
            "rom_spans": {"idle_a_gate": span(4, 0x8D2C, 0x20),
                          "four_asl_helper": span(7, 0xC1F1, 5),
                          "grenade_selection": span(4, 0x8D8E, 0x27)},
            "captures": captures}


def palette_state_report(root: Path) -> dict:
    """Compare raw saved storage; do not synthesize uploads or normalize colors."""
    captures = []
    buffers = {}
    for path in sorted(root.glob("*.fcs")):
        chunks = read_chunks(path)
        ram, hardware = chunks[(1, b"RAM\0")], chunks[(3, b"PRAM")]
        if len(ram) != 2048 or len(hardware) != 32:
            raise ValueError(f"{path}: unexpected RAM/PRAM size")
        cpu = ram[0x140:0x160]
        buffers.setdefault(cpu.hex().upper(), []).append(path.name)
        differences = [{"offset_hex": f"{i:02X}",
                        "cpu_address_hex": f"{0x140 + i:04X}",
                        "cpu_hex": f"{a:02X}", "pram_hex": f"{b:02X}"}
                       for i, (a, b) in enumerate(zip(cpu, hardware)) if a != b]
        captures.append({
            "filename": path.name,
            "sha256": hashlib.sha256(path.read_bytes()).hexdigest(),
            "bank_shadow_hex": f"{ram[0xFB]:02X}",
            "phase_hex": f"{ram[0x14]:02X}",
            "frame_state_0500_hex": f"{ram[0x500]:02X}",
            "cpu_palette_0140_hex": cpu.hex().upper(),
            "saved_pram_hex": hardware.hex().upper(),
            "difference_count": len(differences),
            "background_half_difference_count": sum(
                a != b for a, b in zip(cpu[:16], hardware[:16])),
            "sprite_half_difference_count": sum(
                a != b for a, b in zip(cpu[16:], hardware[16:])),
            "differences": differences})
    return {"schema_version": 1,
            "scope": "Raw CPU $0140-$015F versus saved PRAM storage. "
                     "No palette alias normalization, rendering, upload or transition "
                     "is executed. Equal CPU buffers do not prove common ancestry.",
            "capture_count": len(captures),
            "exact_match_count": sum(not c["difference_count"] for c in captures),
            "shared_cpu_buffers": [{"cpu_palette_0140_hex": value, "filenames": names}
                                   for value, names in buffers.items() if len(names) > 1],
            "captures": captures}


def scroll_state_report(root: Path) -> dict:
    """Compare room coordinates, pending register writes and saved PPU chunks.

    These are separate observations, not a reconstructed viewport. In
    particular RADD is a saved PPU address, not a world-space camera position.
    """
    captures = []
    for path in sorted(root.glob("*.fcs")):
        chunks = read_chunks(path)
        for section, name, size in ((1, b"RAM\0", 2048), (3, b"PPUR", 4),
                                    (3, b"RADD", 2), (3, b"TADD", 2),
                                    (3, b"XOFF", 1), (3, b"VTGL", 1)):
            if len(chunks[(section, name)]) != size:
                raise ValueError(f"{path}: unexpected {name!r} size")
        ram = chunks[(1, b"RAM\0")]
        registers = chunks[(3, b"PPUR")]
        captures.append({
            "filename": path.name,
            "sha256": hashlib.sha256(path.read_bytes()).hexdigest(),
            "bank_shadow_hex": f"{ram[0xFB]:02X}",
            "phase_hex": f"{ram[0x14]:02X}",
            "room_scroll_0018_001a_hex": ram[0x18:0x1B].hex().upper(),
            "scroll_write_y_00fc_hex": f"{ram[0xFC]:02X}",
            "scroll_write_x_00fd_hex": f"{ram[0xFD]:02X}",
            "ppumask_shadow_00fe_hex": f"{ram[0xFE]:02X}",
            "ppuctrl_shadow_00ff_hex": f"{ram[0xFF]:02X}",
            "saved_ppur_hex": registers.hex().upper(),
            "saved_radd_raw_hex": chunks[(3, b"RADD")].hex().upper(),
            "saved_tadd_raw_hex": chunks[(3, b"TADD")].hex().upper(),
            "saved_xoff_hex": chunks[(3, b"XOFF")].hex().upper(),
            "saved_vtgl_hex": chunks[(3, b"VTGL")].hex().upper(),
            "ppuctrl_matches_shadow": registers[0] == ram[0xFF],
            "ppumask_matches_shadow": registers[1] == ram[0xFE],
            "xoff_matches_scroll_write_low_bits":
                chunks[(3, b"XOFF")][0] == (ram[0xFD] & 7),
            "horizontal_write_matches_room_fine": ram[0xFD] == ram[0x19],
            "vertical_write_matches_room_vertical": ram[0xFC] == ram[0x1A]})
    fields = ("ppuctrl_matches_shadow", "ppumask_matches_shadow",
              "xoff_matches_scroll_write_low_bits",
              "horizontal_write_matches_room_fine",
              "vertical_write_matches_room_vertical")
    return {"schema_version": 1,
            "scope": "Saved instants only. Raw FCEUX chunks are retained in file "
                     "byte order. Equality does not establish write order or a "
                     "viewport; room scroll and PPU state have different owners.",
            "capture_count": len(captures),
            "match_counts": {key: sum(c[key] for c in captures) for key in fields},
            "captures": captures}


def pause_state_report(root: Path) -> dict:
    """Keep pause backup bytes distinct from active video and other bank aliases."""
    rom = (root.parent / "golgo13tse.nes").read_bytes()
    if rom[:4] != b"NES\x1a" or rom[4] != 8 or rom[6] & 4:
        raise ValueError("expected eight-bank iNES ROM without trainer")
    cdl = cdl_inventory(root)
    mask = next(root.glob("*.cdl")).read_bytes()
    evidence = []
    # Physical 16 KiB banks; fixed CPU $C000-$FFFF resides in bank seven.
    for bank, address, size, role in (
            (7, 0xE620, 9, "select pause shadow before the later backup"),
            (1, 0x8041, 8, "four frame target words"),
            (1, 0x85A0, 24, "save and restore RAM video shadows"),
            (1, 0x80AE, 19, "restore shadows then explicitly select gameplay")):
        offset = bank * 0x4000 + address - (0xC000 if bank == 7 else 0x8000)
        evidence.append({"prg_bank_16k": bank, "cpu_address_hex": f"{address:04X}",
                         "physical_prg_offset_hex": f"{offset:05X}", "role": role,
                         "rom_bytes_hex": rom[16 + offset:16 + offset + size].hex().upper(),
                         "cdl_flags_hex": mask[offset:offset + size].hex().upper()})
    captures = []
    for path in sorted(root.glob("*.fcs")):
        chunks = read_chunks(path)
        ram = chunks[(1, b"RAM\0")]
        if len(ram) != 2048 or len(chunks[(16, b"DREG")]) != 4:
            raise ValueError(f"{path}: unexpected RAM or mapper chunk size")
        item = {"filename": path.name,
                "sha256": hashlib.sha256(path.read_bytes()).hexdigest(),
                "bank_shadow_hex": f"{ram[0xFB]:02X}",
                "phase_hex": f"{ram[0x14]:02X}",
                "frame_byte_hex": f"{ram[0x500]:02X}",
                "raw_0510_0517_hex": ram[0x510:0x518].hex().upper(),
                "raw_0550_0557_hex": ram[0x550:0x558].hex().upper(),
                "pause_route_selected": ram[0xFB] == 1 and ram[0x14] != 0x13}
        # Bytes in other routes are retained as raw evidence, never decoded
        # as a pause timer or video backup merely because the addresses match.
        if item["pause_route_selected"]:
            table_offset = 0x4000 + 0x41 + ((ram[0x500] << 1) & 0xFF)
            item["pause"] = {
                "selected_target_hex": f"{int.from_bytes(rom[16 + table_offset:18 + table_offset], 'little'):04X}",
                "saved_video_shadows_hex": ram[0x510:0x518].hex().upper(),
                "current_video_shadows_hex": ram[0xF8:0x100].hex().upper(),
                "saved_mmc1_dreg_hex": chunks[(16, b"DREG")].hex().upper(),
                "saved_ppu_registers_hex": chunks[(3, b"PPUR")].hex().upper(),
                "room_scroll_coarse_fine_vertical_hex": ram[0x18:0x1B].hex().upper(),
                "remaining_ticks": int.from_bytes(ram[0x550:0x552], "little"),
                "auxiliary_edge_count": ram[0x552],
                "previous_raw_port_sample_hex": f"{ram[0x553]:02X}",
                "logical_input_hex": ram[0x10B:0x10E].hex().upper()}
        captures.append(item)
    return {"schema_version": 1,
            "scope": "Static captured state and cumulative CDL, not a pause/resume trace. "
                     "Only bank-shadow-one captures outside phase $13 receive pause field interpretations; "
                     "phase $13 uses bank-one pan/zoom work.",
            "rom_sha256": hashlib.sha256(rom).hexdigest(),
            "cdl_sha256": cdl["sha256"], "rom_evidence": evidence,
            "captures": captures}


def scene_event_report(root: Path) -> dict:
    """Correlate retained event keys with both ROM lists, without executing them."""
    rom = (root.parent / "golgo13tse.nes").read_bytes()
    if rom[:4] != b"NES\x1a" or rom[4] != 8 or rom[6] & 4:
        raise ValueError("expected eight-bank iNES ROM without trainer")
    cdl_inventory(root)  # Validate the mask length and unique input file.
    mask = next(root.glob("*.cdl")).read_bytes()

    def offset(address: int) -> int:
        if not 0xC000 <= address < 0x10000:
            raise ValueError("event table escaped fixed PRG bank")
        return 7 * 0x4000 + address - 0xC000

    def byte(address: int) -> int:
        return rom[16 + offset(address)]

    tables = []
    for family, table in (("primary", 0xD883), ("secondary", 0xD88B)):
        for event_class in range(4):
            address = table + 2 * event_class
            pointer = byte(address) | byte(address + 1) << 8
            entries = []
            for index in range(128):
                entry = pointer + 2 * index
                room = byte(entry)
                if room == 0xFF:
                    break
                packed = byte(entry + 1)
                entries.append({"address_hex": f"{entry:04X}",
                                "room_hex": f"{room:02X}",
                                "scroll_hex": f"{packed & 15:02X}",
                                "effect_hex": f"{packed >> 4:02X}"})
            else:
                raise ValueError("unterminated scene event list")
            size = 2 * len(entries) + 1
            tables.append({"family": family, "event_class": event_class,
                           "pointer_hex": f"{pointer:04X}", "entries": entries,
                           "raw_hex": bytes(byte(pointer + i) for i in range(size)).hex().upper(),
                           "cdl_flags_hex": mask[offset(pointer):offset(pointer) + size].hex().upper()})

    captures = []
    for path in sorted(root.glob("*.fcs")):
        ram = read_ram(path)
        candidates = {}
        for family in ("primary", "secondary"):
            selected = next((t for t in tables if t["family"] == family and
                             t["event_class"] == ram[0x16]), None)
            candidates[family] = (next((e for e in selected["entries"] if
                int(e["room_hex"], 16) == ram[0x17] and
                int(e["scroll_hex"], 16) == ram[0x18]), None) if selected else None)
        captures.append({"filename": path.name,
                         "sha256": hashlib.sha256(path.read_bytes()).hexdigest(),
                         "bank_shadow_hex": f"{ram[0xFB]:02X}",
                         "phase_hex": f"{ram[0x14]:02X}",
                         "event_class_hex": f"{ram[0x16]:02X}",
                         "active_room_hex": f"{ram[0x17]:02X}",
                         "coarse_scroll_hex": f"{ram[0x18]:02X}",
                         "effect_id_hex": f"{ram[0x405]:02X}",
                         "effect_stage_hex": f"{ram[0x438]:02X}",
                         "effect_schedule_index_hex": f"{ram[0x439]:02X}",
                         "effect_delay_hex": f"{ram[0x43A]:02X}",
                         "fixed_phase_two_route": ram[0xFB] == 0 and ram[0x14] == 2,
                         "lookup_candidates": candidates})
    return {"schema_version": 1,
            "scope": "Static exact-key candidates in both families, not an executed "
                     "lookup or effect transition. Retained fields can belong to an "
                     "enclosing scene. CDL flags are cumulative; offsets exclude header.",
            "rom_sha256": hashlib.sha256(rom).hexdigest(),
            "cdl_sha256": hashlib.sha256(mask).hexdigest(),
            "tables": tables, "captures": captures}


def write_inventory(root: Path, output: Path) -> None:
    """Retain raw observations and hashes; filenames supply the visual labels."""
    addresses = (0x13, 0x14, 0x16, 0x17, 0x28, 0x29, 0x38, 0x39,
                 0x3A, 0x3B, 0x6A, 0x6B, 0x6C, 0x6D, 0x6E, 0x6F,
                 0x400, 0x402, 0x403, 0x405, 0x410, 0x418, 0x41B,
                 0x41D, 0x421, 0x500, 0x501, 0x502, 0x516, 0x517, 0x518,
                 0x519, 0x51A, 0x51F)
    captures = []
    retained = {(1, b"RAM\0"), (3, b"NTAR"), (3, b"PRAM"),
                (3, b"SPRA"), (3, b"PPUR"), (3, b"RADD"),
                (3, b"TADD"), (16, b"DREG"), (16, b"WRAM")}
    for path in sorted(root.glob("*.fcs")):
        chunks = read_chunks(path)
        ram = chunks[(1, b"RAM\0")]
        if len(ram) != 2048:
            raise ValueError(f"{path}: unexpected CPU RAM size")
        captures.append({
            "filename": path.name,
            "sha256": hashlib.sha256(path.read_bytes()).hexdigest(),
            "saved_frame": int.from_bytes(chunks[(4, b"FRAM")], "little"),
            "cpu_pc_hex": chunks[(1, b"PC\0\0")][::-1].hex().upper(),
            "cpu_registers_hex": cpu_registers(chunks),
            "ram_hex": {f"{a:04X}": f"{ram[a]:02X}" for a in addresses},
            "ram_mapper_shadows_hex": ram[0xF8:0xFC].hex().upper(),
            "mmc1_dreg_hex": chunks[(16, b"DREG")].hex().upper(),
            "ppu_registers_hex": chunks[(3, b"PPUR")].hex().upper(),
            "named_chunk_count": len(chunks),
            "chunks": [{"section": section, "name_hex": name.hex().upper(),
                        "bytes": len(data),
                        "sha256": hashlib.sha256(data).hexdigest()}
                       for (section, name), data in sorted(chunks.items())
                       if (section, name) in retained]})
    report = {"schema_version": 2,
              "scope": "Offline captures, not transition traces. CDL is cumulative. "
                       "Chunk hashes cover selected CPU/PPU/mapper/WRAM members; "
                       "named chunk count excludes raw section 8. Hashes identify "
                       "supplied files, not compatibility with the local ROM.",
              "rom_sha256": hashlib.sha256(
                  (root.parent / "golgo13tse.nes").read_bytes()).hexdigest(),
              "captures": captures, "cdl": cdl_inventory(root)}
    output.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(f"Wrote {len(captures)} captures and CDL inventory to {output}")


def main() -> None:
    root = Path(__file__).resolve().parents[1] / "golgo_saves"
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--compare", nargs=2, metavar=("FIRST", "SECOND"),
                        help="compare named CPU/PPU chunks of two .fcs files")
    parser.add_argument("--registers", action="store_true",
                        help="show saved CPU registers, frame, bank shadow, and phase")
    parser.add_argument("--hardware", action="store_true",
                        help="show RAM mapper shadows and saved MMC1/PPU state")
    parser.add_argument("--ppu-layout", action="store_true",
                        help="report sprite tile selection, mirroring, and CPU/PPU OAM differences")
    parser.add_argument("--palette-state", action="store_true",
                        help="compare CPU palette buffers with saved PPU palette storage")
    parser.add_argument("--scroll-state", action="store_true",
                        help="compare room scroll, register shadows and saved PPU address/latch chunks")
    parser.add_argument("--scene-events", action="store_true",
                        help="correlate retained event keys/effects with both fixed-bank ROM lists")
    parser.add_argument("--pause-state", action="store_true",
                        help="separate pause video backups, active hardware, and other bank aliases")
    parser.add_argument("--addresses", nargs="+", metavar="HEX",
                        help="show selected CPU RAM offsets in hexadecimal")
    parser.add_argument("--inventory", type=Path, metavar="OUTPUT_JSON",
                        help="write capture/chunk hashes, state bytes, and CDL counts")
    parser.add_argument("--cdl", action="store_true",
                        help="show cumulative physical PRG/CHR access counts as JSON")
    parser.add_argument("--dispatch-cdl", action="store_true",
                        help="cross-reference maze/opening ROM dispatch tables, CDL, and saves")
    parser.add_argument("--room-records", action="store_true",
                        help="compare retained room metadata with bank-zero ROM records and CDL")
    parser.add_argument("--pan-zoom", action="store_true",
                        help="show pan/zoom object records, retained handlers, shot fields, and CDL entries")
    parser.add_argument("--side-scroll", action="store_true",
                        help="show captured bank-zero action objects, bank-six images, and OAM allocations")
    parser.add_argument("--audio", action="store_true",
                        help="show retained sound-driver voices, queues, stacks, APU chunks, and stream CDL bytes")
    parser.add_argument("--maze-graphics", action="store_true",
                        help="resolve live maze images and compare admitted records with CPU/hardware OAM")
    parser.add_argument("--maze-lookups", action="store_true",
                        help="compare maze map offsets, object candidates, and exact-facing room events")
    parser.add_argument("--encounter-objects", action="store_true",
                        help="compare dialogue record selection, cached visuals, glyph sprites, and hardware OAM")
    parser.add_argument("--input-resources", action="store_true",
                        help="report logical input, raw emulator input chunks, health, ammo, and maze inventory")
    parser.add_argument("--maze-input", action="store_true",
                        help="cross-reference retained maze input with exact idle-A and fixed-X grenade branches")
    args = parser.parse_args()
    if args.pause_state:
        print(json.dumps(pause_state_report(root), indent=2))
        return
    if args.scene_events:
        print(json.dumps(scene_event_report(root), indent=2))
        return
    if args.scroll_state:
        print(json.dumps(scroll_state_report(root), indent=2))
        return
    if args.palette_state:
        print(json.dumps(palette_state_report(root), indent=2))
        return
    if args.maze_input:
        print(json.dumps(maze_input_report(root), indent=2))
        return
    if args.maze_graphics:
        print(json.dumps(maze_graphics_report(root), indent=2))
        return
    if args.input_resources:
        print(json.dumps(input_resource_report(root), indent=2))
        return
    if args.encounter_objects:
        print(json.dumps(encounter_object_report(root), indent=2))
        return
    if args.maze_lookups:
        print(json.dumps(maze_lookup_report(root), indent=2))
        return
    if args.audio:
        print(json.dumps(audio_report(root), indent=2))
        return
    if args.side_scroll:
        print(json.dumps(side_scroll_report(root), indent=2))
        return
    if args.room_records:
        print(json.dumps(room_record_report(root), indent=2))
        return
    if args.pan_zoom:
        print(json.dumps(pan_zoom_report(root), indent=2))
        return
    if args.ppu_layout:
        print(json.dumps([ppu_layout(path) for path in sorted(root.glob("*.fcs"))],
                         indent=2))
        return
    if args.inventory:
        write_inventory(root, args.inventory)
        return
    if args.cdl:
        print(json.dumps(cdl_inventory(root), indent=2))
        return
    if args.dispatch_cdl:
        dispatch_cdl_report(root)
        return
    if args.compare:
        compare_snapshots(*(root / name for name in args.compare))
        return
    if args.registers:
        print("filename|PC|A|X|Y|S|P|frame|$00FB|$0014")
        for path in sorted(root.glob("*.fcs")):
            chunks = read_chunks(path)
            ram = chunks[(1, b"RAM\0")]
            registers = cpu_registers(chunks)
            frame = int.from_bytes(chunks[(4, b"FRAM")], "little")
            print(path.name + "|" + "|".join(registers.values()) +
                  f"|{frame}|{ram[0xFB]:02X}|{ram[0x14]:02X}")
        return
    if args.hardware:
        print("filename|RAM $F8-$FB|MMC1 DREG|PPU PPUR|PPU RADD|PPU TADD")
        for path in sorted(root.glob("*.fcs")):
            chunks = read_chunks(path)
            ram = chunks[(1, b"RAM\0")]
            fields = (ram[0xF8:0xFC], chunks[(16, b"DREG")],
                      chunks[(3, b"PPUR")], chunks[(3, b"RADD")],
                      chunks[(3, b"TADD")])
            print(path.name + "|" + "|".join(field.hex().upper()
                                              for field in fields))
        return
    # Keep $051F in the default view: bank four initializes it to three and
    # spends it on an A-triggered object action. Its grenade name comes from
    # the annotated trap-wall pair, so do not use it outside the maze route.
    addresses = (tuple(int(value.removeprefix("$"), 16)
                       for value in args.addresses)
                 if args.addresses else
                 (0x13, 0x14, 0x16, 0x17, 0x40, 0x41, 0xFB,
                  0x402, 0x405, 0x410, 0x421, 0x500, 0x501, 0x502,
                  0x516, 0x517, 0x518, 0x519,
                  0x51A, 0x51B, 0x51C, 0x51F, 0x54A, 0x54B, 0x54C))
    if any(not 0 <= address < 0x800 for address in addresses):
        parser.error("CPU RAM addresses must be between 0000 and 07FF")
    print("filename|" + "|".join(f"{addr:04X}" for addr in addresses))
    for path in sorted(root.glob("*.fcs")):
        ram = read_ram(path)
        print(path.name + "|" + "|".join(f"{ram[addr]:02X}" for addr in addresses))


if __name__ == "__main__":
    main()

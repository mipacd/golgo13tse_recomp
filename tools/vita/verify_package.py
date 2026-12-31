"""Check Vita launcher image restrictions in the actual packaged VPK (stdlib only)."""
from pathlib import Path, PurePosixPath
import struct
import sys
import xml.etree.ElementTree as ET
import zipfile
import zlib

IMAGES={
    "sce_sys/icon0.png":(128,128),
    "sce_sys/livearea/contents/bg.png":(840,500),
    "sce_sys/livearea/contents/startup.png":(280,158),
}


def verify_png(data,size,name):
    if not data.startswith(b"\x89PNG\r\n\x1a\n"):
        raise ValueError(f"{name}: invalid PNG signature")
    chunks=[];at=8
    while at<len(data):
        if at+12>len(data):raise ValueError(f"{name}: truncated PNG")
        length,kind=struct.unpack_from(">I4s",data,at)
        end=at+12+length
        if end>len(data):raise ValueError(f"{name}: truncated PNG chunk")
        payload=data[at+8:end-4]
        if zlib.crc32(kind+payload)!=struct.unpack_from(">I",data,end-4)[0]:
            raise ValueError(f"{name}: bad PNG checksum")
        chunks.append((kind,payload));at=end
    if not chunks or chunks[0][0]!=b"IHDR" or len(chunks[0][1])!=13 or chunks[-1]!=(b"IEND",b""):
        raise ValueError(f"{name}: invalid PNG structure")
    width,height,depth,color,compression,filtering,interlace=struct.unpack(">IIBBBBB",chunks[0][1])
    if (width,height)!=size:raise ValueError(f"{name}: expected {size[0]}x{size[1]}")
    if (depth,color,compression,filtering,interlace)!=(8,3,0,0,0):
        raise ValueError(f"{name}: use an 8-bit indexed, non-interlaced PNG; RGBA can cause Vita error 0x8010113D")
    palettes=[payload for kind,payload in chunks if kind==b"PLTE"]
    if len(palettes)!=1 or not 3<=len(palettes[0])<=768 or len(palettes[0])%3:
        raise ValueError(f"{name}: invalid PNG palette")
    kinds=[kind for kind,_ in chunks]
    if b"IDAT" not in kinds or kinds.index(b"PLTE")>kinds.index(b"IDAT"):
        raise ValueError(f"{name}: PNG palette must precede image data")
    if not name.endswith("startup.png") and b"tRNS" in kinds:
        raise ValueError(f"{name}: transparency is reserved for the startup image")
    # A PNG header alone cannot prove the pixel stream is valid. Fully check
    # its dimensions and filters too, without requiring Pillow or pngquant.
    decoder=zlib.decompressobj()
    limit=(width+1)*height
    raw=decoder.decompress(b"".join(payload for kind,payload in chunks if kind==b"IDAT"),limit+1)
    if len(raw)!=limit or not decoder.eof or decoder.unused_data or any(raw[y*(width+1)]>4 for y in range(height)):
        raise ValueError(f"{name}: invalid PNG pixel stream")


def verify_package(path):
    with zipfile.ZipFile(path) as package:
        # Check the original ZIP spelling before ZipInfo normalizes host paths.
        names=[entry.orig_filename for entry in package.infolist()]
        if len(set(names))!=len(names):raise ValueError("Duplicate files in VPK")
        for name in names:
            member=PurePosixPath(name.lower())
            if member.is_absolute() or '..' in member.parts or '\\' in name:
                raise ValueError("Unsafe VPK path: "+name)
            if (member.suffix in {'.nes','.ips'} or 'assets' in member.parts or
                    (member.suffix=='.bin' and member.as_posix()!='eboot.bin')):
                raise ValueError("Game data must stay outside the ROM-free VPK: "+name)
        if package.testzip():raise ValueError("VPK ZIP checksum failure")
        for name,size in IMAGES.items():verify_png(package.read(name),size,name)
        template=ET.fromstring(package.read("sce_sys/livearea/contents/template.xml"))
        if template.tag!="livearea" or template.findtext("livearea-background/image")!="bg.png" or template.findtext("gate/startup-image")!="startup.png":
            raise ValueError("LiveArea template does not reference the packaged images")
    print(f"PASS: ROM-free Vita VPK, indexed LiveArea PNGs, dimensions, pixel streams, XML and ZIP: {path}")


if __name__=="__main__":
    try:verify_package(Path(sys.argv[1]))
    except (IndexError,OSError,ValueError,KeyError,struct.error,zlib.error,zipfile.BadZipFile,ET.ParseError) as error:
        sys.exit(f"Invalid Vita package: {error}")

"""Generate Vita-compatible indexed launcher PNGs using only the stdlib."""
from pathlib import Path
import struct
import sys
import zlib

GLYPHS={"G":(3,4,5,5,3),"O":(2,5,5,5,2),"L":(4,4,4,4,7),
        "1":(2,6,2,2,7),"3":(7,1,7,1,7)," ":(0,0,0,0,0)}

def png(path,width,height,label,scale):
    # The Vita installer rejects truecolor/RGBA LiveArea images (0x8010113D),
    # even though desktop PNG readers and the installed shell can display them.
    # Use 8-bit palette indices, no interlacing and an opaque palette throughout.
    pixels=bytearray(width*height)
    left=(width-(len(label)*4-1)*scale)//2;top=(height-5*scale)//2
    for i,char in enumerate(label):
        for y,bits in enumerate(GLYPHS[char]):
            for x in range(3):
                if not bits & (4>>x):continue
                for dy in range(scale):
                    for dx in range(scale):
                        at=(top+y*scale+dy)*width+left+(i*4+x)*scale+dx
                        pixels[at]=1
    def chunk(kind,data):
        return struct.pack(">I",len(data))+kind+data+struct.pack(">I",zlib.crc32(kind+data))
    raw=b"".join(b"\0"+pixels[y*width:(y+1)*width] for y in range(height))
    palette=bytes((16,26,39,119,226,210))+bytes(254*3)
    path.write_bytes(b"\x89PNG\r\n\x1a\n"+chunk(b"IHDR",struct.pack(">IIBBBBB",width,height,8,3,0,0,0))+
                     chunk(b"PLTE",palette)+chunk(b"IDAT",zlib.compress(raw,9))+chunk(b"IEND",b""))

if __name__=="__main__":
    output=Path(sys.argv[1]);output.mkdir(parents=True,exist_ok=True)
    png(output/"icon0.png",128,128,"G13",9)
    png(output/"bg.png",840,500,"GOLGO 13",20)
    png(output/"startup.png",280,158,"GOLGO 13",7)

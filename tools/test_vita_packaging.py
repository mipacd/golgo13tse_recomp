"""ROM-free regression tests for Vita's installer image requirements."""
from contextlib import redirect_stdout
from io import StringIO
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
import zipfile
import zlib

ROOT=Path(__file__).resolve().parent.parent
sys.path.insert(0,str(ROOT/'tools/vita'))
from verify_package import IMAGES,verify_package,verify_png


def chunk(kind,payload):
    return struct.pack('>I',len(payload))+kind+payload+struct.pack('>I',zlib.crc32(kind+payload))


def rgba_png(width,height):
    # A valid desktop-readable PNG of the same format we accidentally shipped.
    header=struct.pack('>IIBBBBB',width,height,8,6,0,0,0)
    pixels=(b'\0'+bytes((16,26,39,255))*width)*height
    return b'\x89PNG\r\n\x1a\n'+chunk(b'IHDR',header)+chunk(b'IDAT',zlib.compress(pixels))+chunk(b'IEND',b'')


class VitaPackagingTests(unittest.TestCase):
    def setUp(self):
        self.temporary=tempfile.TemporaryDirectory();self.addCleanup(self.temporary.cleanup)
        self.folder=Path(self.temporary.name)
        subprocess.run([sys.executable,str(ROOT/'tools/vita/create_livearea.py'),str(self.folder)],check=True)

    def package(self,replace=None):
        files={name:(self.folder/Path(name).name).read_bytes() for name in IMAGES}
        files['sce_sys/livearea/contents/template.xml']=(ROOT/'src/platform/vita/template.xml').read_bytes()
        files.update(replace or {})
        result=self.folder/'fixture.vpk'
        with zipfile.ZipFile(result,'w') as package:
            for name,data in files.items():package.writestr(name,data)
        return result

    def test_actual_generated_assets_and_packaged_template(self):
        with redirect_stdout(StringIO()):verify_package(self.package())
        for name,size in IMAGES.items():
            png=(self.folder/Path(name).name).read_bytes()
            self.assertEqual(struct.unpack_from('>IIBBBBB',png,16),(*size,8,3,0,0,0))
            verify_png(png,size,name)

    def test_previous_rgba_package_is_rejected(self):
        for name,size in IMAGES.items():
            with self.subTest(image=name),self.assertRaisesRegex(ValueError,'0x8010113D'):
                verify_package(self.package({name:rgba_png(*size)}))

    def test_wrong_dimensions_and_damaged_pixels_are_rejected(self):
        png=(self.folder/'icon0.png').read_bytes()
        with self.assertRaisesRegex(ValueError,'expected 280x158'):
            verify_png(png,(280,158),'startup.png')
        damaged=bytearray(png);damaged[-5]^=1
        with self.assertRaisesRegex(ValueError,'checksum'):
            verify_png(damaged,(128,128),'icon0.png')
        # Valid chunk CRCs do not make a truncated image stream valid.
        header=chunk(b'IHDR',struct.pack('>IIBBBBB',128,128,8,3,0,0,0))
        palette=chunk(b'PLTE',bytes(768))
        incomplete=png[:8]+header+palette+chunk(b'IDAT',zlib.compress(b'\0\0'))+chunk(b'IEND',b'')
        with self.assertRaisesRegex(ValueError,'pixel stream'):
            verify_png(incomplete,(128,128),'icon0.png')

    def test_wrong_livearea_reference_is_rejected(self):
        template=(ROOT/'src/platform/vita/template.xml').read_bytes().replace(b'bg.png',b'absent.png')
        with self.assertRaisesRegex(ValueError,'template'):
            verify_package(self.package({'sce_sys/livearea/contents/template.xml':template}))

    def test_game_data_cannot_be_packaged(self):
        for name in ('golgo13tse.nes','DECENSOR.IPS','prg.bin','chr.bin','data/PRG.BIN','assets/tiles.dat'):
            with self.subTest(name=name),self.assertRaisesRegex(ValueError,'outside the ROM-free VPK'):
                verify_package(self.package({name:b'fixture game data'}))
        with redirect_stdout(StringIO()):
            verify_package(self.package({'eboot.bin':b'fixture executable'}))

    def test_unsafe_package_paths_are_rejected(self):
        for name in ('../outside','/absolute',r'data\file'):
            path=self.package({name:b'fixture'})
            # ZipInfo normalizes backslashes on Windows. Patch both ZIP name
            # records so the validator sees the malformed path on every host.
            if '\\' in name:path.write_bytes(path.read_bytes().replace(name.replace('\\','/').encode(),name.encode()))
            with self.subTest(name=name),self.assertRaisesRegex(ValueError,'Unsafe VPK path'):
                verify_package(path)


if __name__=='__main__':unittest.main()

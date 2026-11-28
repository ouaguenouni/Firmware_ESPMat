"""Extract Col des neiges from the station atlas and render the radio's dial thumbnails."""
from pathlib import Path
import struct, subprocess, tempfile, zlib
root = Path(__file__).resolve().parents[1]
atlas = (root/'media/street-designs.bin').read_bytes()
offsets = struct.unpack_from('<'+'H'*atlas[4], atlas, 5)
(root/'media/col-des-neiges.bin').write_bytes(atlas[:4]+bytes([1,7,0])+atlas[offsets[2]:offsets[3]])
with tempfile.TemporaryDirectory() as temporary:
    executable = Path(temporary)/'dials'
    subprocess.run(['c++','-std=c++11','-Iinclude','tools/box_thumbnails.cpp','-o',str(executable)],cwd=root,check=True)
    rgb = subprocess.check_output([str(executable)],cwd=root)
count, remainder = divmod(len(rgb), 64*32*3)
if not count or remainder:
    raise ValueError('Le moteur doit produire un nombre entier de cadrans de 64 × 32 pixels.')
def png_chunk(kind,data):
    return struct.pack('>I',len(data))+kind+data+struct.pack('>I',zlib.crc32(kind+data))
height = 32*count
scan = b''.join(b'\0'+rgb[y*192:(y+1)*192] for y in range(height))
(root/'media/box-themes.png').write_bytes(b'\x89PNG\r\n\x1a\n'+png_chunk(b'IHDR',struct.pack('>IIBBBBB',64,height,8,2,0,0,0))+png_chunk(b'IDAT',zlib.compress(scan,9))+png_chunk(b'IEND',b''))

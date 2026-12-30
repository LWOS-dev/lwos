"""Create a marked emulator-only working copy. Never overwrite an existing disk."""
from pathlib import Path
import struct
import sys

def create(source, target):
    data = bytearray(source.read_bytes())
    if (len(data) != 131040*512 or data[510:512] != b'\x55\xaa'
        or data[440:446] != bytes(6) or data[446] != 128 or data[450] != 12
        or struct.unpack_from('<II',data,454) != (2048,128992) or any(data[462:510])):
        raise ValueError('expected the original single-volume LWOS image')
    data[440:444] = b'P04L'
    with target.open('xb') as out:
        out.write(data)
        out.truncate(256*1024**2)

if __name__ == '__main__':
    create(Path(sys.argv[1]), Path(sys.argv[2]))

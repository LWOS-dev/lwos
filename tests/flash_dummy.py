"""Generate a disposable x86 boot image for the P02 two-boot test."""
import sys
import zlib
from pathlib import Path


def dummy():
    data = bytearray((i * 13 + 9) % 251 for i in range(129 * 512))
    # Write a green P to VGA text memory and halt.
    data[:15] = bytes.fromhex('b800b88ec026c7060000502ff4ebfd')
    data[510:512] = b'\x55\xaa'
    return data


if __name__ == '__main__':
    image = dummy()
    if len(sys.argv) == 1:
        with Path('UPDATE.IMG').open('xb') as out:
            out.write(image)
        print(f'mkfat --arm {zlib.crc32(image):08x}')
    else:
        with Path(sys.argv[1]).open('rb') as disk:
            for name, offset, origin in [('prefix', 0, 0), ('tail', -len(image), 2)]:
                disk.seek(offset, origin)
                if disk.read(len(image)) != image:
                    raise SystemExit(f'wrong {name}')
        print('PASS: dummy prefix and tail match')

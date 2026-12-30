"""Build the P04 three-volume layout on a fresh simulator image."""
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile

SECTOR = 512
END = 524288
# slot, start, exclusive end, FAT label
VOLUMES = ((2, 131072, 262144, 'DATA'), (3, 360448, END, 'RECOVERY'))


def build(source, target):
    # Refuse an existing partition table or unclaimed data in the experiment area.
    with source.open('rb') as src:
        prefix = bytearray(src.read(131072 * SECTOR))
        if (source.stat().st_size != END * SECTOR or prefix[440:444] != b'P04L'
                or prefix[510:512] != b'\x55\xaa' or prefix[446] != 128
                or prefix[450] != 12 or struct.unpack_from('<II', prefix, 454) != (2048, 128992)
                or any(prefix[462:510]) or any(prefix[131040 * SECTOR:])):
            raise ValueError('expected the blank P04 laboratory layout')
        while chunk := src.read(1024 * 1024):
            if chunk.count(0) != len(chunk):
                raise ValueError('experiment area contains data')
    with tempfile.TemporaryDirectory(dir=target.parent) as work:
        image = Path(work) / 'layout.img'
        with image.open('w+b') as out:
            out.write(prefix)
            out.truncate(END * SECTOR)
            for slot, start, end, label in VOLUMES:
                count = end - start
                volume = Path(work) / label
                with volume.open('wb') as f:
                    f.truncate(count * SECTOR)
                subprocess.run(['mkfs.fat', '-F', '32', '-s', '1', '-S', '512',
                                '-h', str(start), '-n', label, str(volume)], check=True)
                with volume.open('rb') as f:
                    boot = f.read(SECTOR)
                    if struct.unpack_from('<II', boot, 28) != (start, count):
                        raise ValueError('BPB geometry mismatch')
                    f.seek(0)
                    out.seek(start * SECTOR)
                    shutil.copyfileobj(f, out)
                out.seek(446 + (slot - 1) * 16)
                out.write(struct.pack('<B3sB3sII', 0, b'\xfe\xff\xff', 12,
                                      b'\xfe\xff\xff', start, count))
        verify(image, prefix, Path(work))
        # Atomic publication without overwriting a previous experiment.
        target.hardlink_to(image)


def verify(image, prefix, work):
    with image.open('rb') as src:
        actual = src.read(len(prefix))
        if actual[:462] != prefix[:462] or actual[494:] != prefix[494:]:
            raise ValueError('protected area changed')
        for slot, start, end, label in VOLUMES:
            entry = 446 + (slot - 1) * 16
            if (actual[entry] or actual[entry+4] != 12 or
                    struct.unpack_from('<II', actual, entry+8) != (start, end-start)):
                raise ValueError('wrong MBR entry')
            src.seek(start * SECTOR)
            volume = work / 'check.img'
            volume.write_bytes(src.read((end-start)*SECTOR))
            subprocess.run(['fsck.fat', '-n', str(volume)], check=True)
            print(f'{slot} {label} [{start},{end})')
        src.seek(262144 * SECTOR)
        if src.read(48 * 1024**2) != bytes(48 * 1024**2):
            raise ValueError('reserved gap changed')


if __name__ == '__main__':
    if sys.argv[1] == '--from-system':
        from part_lab import create
        target = Path(sys.argv[3])
        with tempfile.TemporaryDirectory(dir=target.parent) as work:
            lab = Path(work) / 'lab.img'
            layout = Path(work) / 'layout.img'
            create(Path(sys.argv[2]), lab)
            build(lab, layout)
            layout.replace(target)
    else:
        build(Path(sys.argv[1]), Path(sys.argv[2]))

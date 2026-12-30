"""Build sparse FAT32 data volumes and check the resulting on-disk structures."""
from pathlib import Path
import struct
import subprocess
import tempfile

root = Path(__file__).resolve().parent.parent
with tempfile.TemporaryDirectory() as directory:
    disk = Path(directory)/'disk.img'
    volume = Path(directory)/'volume.img'
    for spc in (8, 16, 32, 64):
        sectors = spc*70000
        with disk.open('wb') as image:
            image.truncate((sectors+2048)*512)
            image.seek(446)
            image.write(struct.pack('<B3sB3sII',0x80,b'\0'*3,12,b'\0'*3,2048,sectors))
            image.seek(510)
            image.write(b'\x55\xaa')
        subprocess.run(['mkfs.fat','-F','32','-s',str(spc),'-h','2048','--offset=2048',str(disk)],check=True)
        args = [str(root/'build/tests/fs_volume_test'),str(disk)]
        if spc==8:
            args.append('keep')
        subprocess.run(args,check=True)
        if spc==8:
            data = subprocess.check_output(['mtype','-i',f'{disk}@@1048576',
                                            '::/TEST/Long file name for testing.bin'])
            assert data == bytes(i%251 for i in range(70000))
        subprocess.run(['dd',f'if={disk}',f'of={volume}','bs=1M','skip=1','conv=sparse','status=none'],check=True)
        subprocess.run(['fsck.fat','-n',str(volume)],check=True)

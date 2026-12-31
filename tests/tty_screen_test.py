"""Exercise the real TTY fullscreen client with CCP and without GHOST on the disk."""
import argparse
import json
import socket
import zlib
import re
import shutil
import subprocess
import tempfile
import time
from pathlib import Path
from ghost_restart_test import ROOT, symbols


def check(machine, release=False, sessions=False, missing=False):
    rm, mon = symbols('resman-session.elf' if sessions else 'resman-tty.elf'), symbols('monitor.elf')
    with tempfile.TemporaryDirectory(prefix='lwos-tty-') as tmp:
        work = Path(tmp)
        disk = work/'test.img'
        source = 'build/release/lwcnc-tty.img' if release else 'build/tty/tty.img'
        if sessions: source='build/sessions/system.img'
        shutil.copyfile(ROOT/source, disk)
        if sessions:
            dst='::/GHOST.EXE' if missing=='stall' else '::/BIN/P05.EXE'
            subprocess.run(['mcopy','-o','-i',f'{disk}@@1048576',str(ROOT/'build/tests/session_probe.exe'),dst],check=True)
        if missing is True:
            subprocess.run(['mdel','-i',f'{disk}@@1048576','::/GHOST.EXE'],check=True)
        if release:
            assert disk.stat().st_size == 131040*512
            # Simulate dd onto a larger physical disk without allocating its tail.
            sectors = 488397168 if machine=='q35' else 131040
            with disk.open('r+b') as target:
                target.truncate(sectors*512)
            with disk.open('rb') as image_file:
                mbr = image_file.read(512)
            assert mbr[440:446] == bytes(6) and mbr[462:510] == bytes(48)
            assert mbr[510:] == b'\x55\xaa'
            assert int.from_bytes(mbr[454:458],'little') == 2048
            assert int.from_bytes(mbr[458:462],'little') == 128992
            for name in ('FLASH.REQ','FLASH.EXE','UPDATE.IMG'):
                assert subprocess.run(['mdir','-i',f'{disk}@@1048576','::/'+name],
                                      capture_output=True).returncode != 0
            boot = subprocess.check_output(['mtype','-i',f'{disk}@@1048576','::/BOOT.INI'])
            assert b'[F]' not in boot
        for name, present in [('GHOST.EXE',sessions and missing is not True),('CCP.EXE',True)]:
            result = subprocess.run(['mdir','-i',f'{disk}@@1048576','::/'+name],
                                    capture_output=True)
            assert (result.returncode==0)==present
        args = ['qemu-system-i386', '-machine', machine, '-accel', 'tcg', '-m', '32',
                '-display', 'none', '-serial', 'none', '-monitor', 'none',
                '-no-reboot', '-drive', f'file={disk},format=raw,if=none,id=disk',
                *(['-device', 'piix3-ide,id=compat'] if machine=='q35' else []),
                '-device', 'ide-hd,drive=disk,bus='+('compat.0' if machine=='q35' else 'ide.0'),
                '-boot', 'c', '-qmp', 'stdio']
        host = device = None
        if release:
            host,device = socket.socketpair()
            host.settimeout(3)
            args.extend(['-netdev',f'socket,id=n0,fd={device.fileno()}',
                         '-device','e1000,netdev=n0,mac=52:54:00:12:34:56'])
        else:
            args.extend(['-nic','none'])
        guest = subprocess.Popen(args, pass_fds=(device.fileno(),) if device else (), stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
        if device: device.close()
        try:
            guest.stdout.readline()

            def qmp(command, **kwargs):
                print(json.dumps(dict(execute=command, arguments=kwargs)), file=guest.stdin, flush=True)
                while True:
                    reply = json.loads(guest.stdout.readline())
                    if 'return' in reply:
                        return
                    if 'error' in reply:
                        raise RuntimeError(reply)

            def memory(address, size):
                file = work/'mem'
                qmp('pmemsave', val=address, size=size, filename=str(file))
                return file.read_bytes()

            def word(address):
                return int.from_bytes(memory(address, 4), 'little')

            def wait_for(predicate):
                deadline = time.monotonic()+10
                while not predicate():
                    if time.monotonic()>deadline:
                        raise AssertionError((machine, word(rm['handle']), memory(word(rm['tty0']+16),480)[::2]))
                    time.sleep(.04)

            def key(name):
                qmp('send-key', keys=[{'type':'qcode','data':name}], **{'hold-time':25})
                time.sleep(.09)

            def image():
                path = work/'view.ppm'
                qmp('screendump', filename=str(path))
                return path.read_bytes()

            qmp('qmp_capabilities')
            wait_for(lambda: word(rm['handle']) and word(rm['keyboard_owner'])==1)
            def cells():
                return memory(word(rm['tty0']+16),word(rm['tty0']+12)*2)[::2]

            def command(line):
                for ch in line:
                    key({' ': 'spc', '-': 'minus', '.': 'dot', '/': 'slash'}.get(ch,ch))
                key('ret')

            prompt = b'[/BIN]$ '
            wait_for(lambda: prompt in cells())
            time.sleep(.2)
            initial = image()
            # Compare the entire frame with unscaled VGA glyphs and a white cursor.
            magic, size, depth, pixels = initial.split(b'\n',3)
            assert magic==b'P6' and depth==b'255'
            width,height = map(int,size.split())
            cols = width//8
            assert word(rm['tty0']+4)==cols and word(rm['tty0']+8)==height//16
            font = bytes(int(v,16) for v in re.findall(r'0x[0-9a-fA-F]{2}',
                         (ROOT/'resource/vgafont.h').read_text()))
            expected = bytearray(width*height*3)
            for y,line in enumerate((b'LWOS CCP v1.0 - Meow Technology',prompt+b' ')):
                for x,ch in enumerate(line):
                    for row in range(16):
                        bits = 255 if y==1 and x==len(prompt) and row>=14 else font[ch*16+row]
                        start = (y*16+row)*width+x*8
                        for col in range(8):
                            if bits & (128>>col):
                                offset = (start+col)*3
                                expected[offset:offset+3] = b'\xff'*3
            assert pixels==expected
            if sessions:
                from sessions_test import exercise
                exercise(machine,rm,word,memory,cells,command,key,image,qmp,wait_for,missing)
                qmp('quit')
                guest.wait(timeout=3)
                print('PASS',machine,'Sessions','missing' if missing is True else missing or 'switch/overlay',flush=True)
                return
            key('x')
            key('backspace')
            command('pwd')
            wait_for(lambda: cells()[2*cols:2*cols+5]==b'/BIN ')
            key('up')
            wait_for(lambda: prompt+b'pwd' in cells()[3*cols:])
            key('ret')
            wait_for(lambda: cells().count(prompt)==3)
            command('ls')
            wait_for(lambda: b'LS.EXE' in cells().upper() and cells().count(prompt)>=2)
            assert image()!=initial
            if release:
                command('service list')
                wait_for(lambda: b'No configured services' in cells())
                command('part list')
                wait_for(lambda: b'label=LWCNC FAT32' in cells() and b'4 free' in cells())
                listing = cells()
                assert f'MBR sectors={sectors}'.encode() in listing
                assert b'1 * c 2048 131040 128992' in listing
                command('part delete 2 --apply')
                wait_for(lambda: b'requires P04 marked lab image' in cells())
                command('df')
                wait_for(lambda: b'free clusters=' in cells())
                command('fsck')
                wait_for(lambda: b'fsck: OK (read only)' in cells())
                command('mkdir demo')
                wait_for(lambda: b'[/BIN]$ mkdir demo' in cells() and cells().rstrip().endswith(prompt.rstrip()))
                command('cp ls.exe demo/test.bin')
                command('mv demo/test.bin demo/longfilename.bin')
                command('stamp demo/longfilename.bin 20240229120000')
                command('rm demo/longfilename.bin')
                command('rmdir demo')
                command('fsck')
                wait_for(lambda: cells().count(b'fsck: OK (read only)')>=2)
                from netrecv_test import lwft_peer
                command('netrecv -d')
                wait_for(lambda: b'INTx-test=PASS' in cells() and b'net: ready' in cells())
                command('netrecv rx.bin')
                wait_for(lambda: b'netrecv: waiting for LWFT' in cells())
                _,ack = lwft_peer(host)
                payload = bytes(range(256))*5
                assert ack(2,0,len(payload),b'rx.bin') == 0
                assert ack(3,1,0,payload[:1024]) == 1024
                assert ack(3,2,1024,payload[1024:]) == len(payload)
                assert ack(4,3,zlib.crc32(payload)) == len(payload)
                wait_for(lambda: b'netrecv: saved 1280 bytes' in cells() and
                         cells().rstrip().endswith(prompt.rstrip()))
                qmp('quit')
                guest.wait(timeout=3)
                received = work/'received'
                subprocess.run(['mcopy','-i',f'{disk}@@1048576','::/BIN/RX.BIN',str(received)],check=True)
                assert received.read_bytes() == payload
                with disk.open('rb') as target:
                    assert target.read(512) == mbr
                print('PASS',machine,'release TTY0 CCP, e1000 INTx, LWFT transfer, FAT readback')
                return
            command('part list')
            wait_for(lambda: b'label=RECOVERY' in cells() and cells().count(prompt)>=2)
            listing = cells()
            assert b'P04 sectors=524288' in listing
            assert b'label=DATA' in listing and b'label=LWCNC FAT32' in listing
            command('exit')
            wait_for(lambda: not word(rm['handle']) and not word(rm['keyboard_owner']))
            key('a')
            wait_for(lambda: b'FILE EXPLORER' in memory(0xb8000,4000)[::2])
            for _ in range(3):
                key('tab')
            count = word(mon['filelist_length'])
            entries = memory(mon['filelist_ptr'], count*24)
            index = next(i for i in range(count) if entries[i*24:i*24+11]==b'TTY     EXE')
            for _ in range(index):
                key('down')
            key('f4')
            wait_for(lambda: word(rm['handle'])!=0)
            token = word(rm['handle'])
            time.sleep(.2)
            wait_for(lambda: prompt in cells())
            wait_for(lambda: image()==initial)
            command('pwd')
            wait_for(lambda: cells()[2*cols:2*cols+5]==b'/BIN ')
            key('esc')
            wait_for(lambda: not word(rm['handle']) and b'FILE EXPLORER' in memory(0xb8000,4000)[::2])
            wait_for(lambda: b'EXIT WITH 00000000' in memory(0xb8000,4000)[::2])
            key('ret')
            key('f7')
            wait_for(lambda: word(rm['handle'])>token and word(rm['keyboard_owner'])!=0)
            wait_for(lambda: prompt in cells())
            wait_for(lambda: image()==initial)
            key('esc')
            wait_for(lambda: not word(rm['handle']) and not word(rm['keyboard_owner']))
            qmp('quit')
            guest.wait(timeout=3)
            print('PASS',machine,'TTY0 CCP, history, ls, monochrome, F4/F7, input returned')
        finally:
            if host: host.close()
            if guest.poll() is None:
                guest.terminate()
                guest.wait(timeout=3)


if __name__=='__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('--release', action='store_true')
    options = parser.parse_args()
    for model in ('pc','q35'):
        check(model, options.release)

"""Real LWOS guest with loopback-only QEMU user forwarding, no TAP or sudo."""
import json
import io
import ftplib
import struct
import shutil
import re
import os
from pathlib import Path
import socket
import subprocess
import tempfile
import time
from sleep_test import ROOT,symbols

ADDR=('127.0.0.1',18080)

def exact(s,n):
    out=bytearray()
    while len(out)<n:
        chunk=s.recv(n-len(out))
        assert chunk,('short echo',len(out),n)
        out.extend(chunk)
    return out

def forward():
    with socket.socket(socket.AF_INET,socket.SOCK_DGRAM) as udp:
        udp.settimeout(1)
        for i in range(6):
            udp.sendto(b'LWOS',ADDR)
            try:
                assert udp.recv(2048)==b'LWOS'
                break
            except socket.timeout:
                if i==5: raise
        for n in (1,255,1024,1472):
            payload=os.urandom(n)
            udp.sendto(payload,ADDR)
            assert udp.recv(2048)==payload
    print('UDP OK',flush=True)
    with socket.create_connection(ADDR,5) as slow, socket.create_connection(ADDR,5) as fast:
        slow.setsockopt(socket.SOL_SOCKET,socket.SO_RCVBUF,4096)
        payload=os.urandom(96000)
        slow.sendall(payload)
        for n in (1,43,1460,4080,32000,131073):
            other=os.urandom(n)
            fast.sendall(other[:7])
            fast.sendall(other[7:])
            assert exact(fast,n)==other
        assert exact(slow,len(payload))==payload
    for i in range(5):
        with socket.create_connection(ADDR,5) as s:
            s.sendall(b'reconnect')
            assert exact(s,9)==b'reconnect'
    print('TCP streams OK',flush=True)
    with socket.create_connection(ADDR,5) as s:
        s.sendall(b'idle')
        assert exact(s,4)==b'idle'
        s.settimeout(20)
        start=time.monotonic()
        try: assert not s.recv(1)
        except ConnectionResetError: pass
        assert time.monotonic()-start>6

def ftp_test(full):
    sample=os.urandom(66001)
    with ftplib.FTP() as ftp:
        ftp.connect('127.0.0.1',2121,timeout=10)
        ftp.login()
        assert ftp.pwd()=='/'
        listing=[]
        ftp.retrlines('LIST',listing.append)
        assert any('COPYING.TXT' in line for line in listing),listing
        # Exercise EPSV in addition to ftplib's IPv4 PASV code path.
        ftp.makepasv=lambda:ftplib.parse229(ftp.sendcmd('EPSV'),ftp.sock.getpeername())
        for name,content in [('COPYING.TXT',(ROOT/'external/network/lwip/COPYING').read_bytes()),
                             ('EMPTY.BIN',b''),('TEST.BIN',sample)]:
            if name!='COPYING.TXT':
                ftp.storbinary('STOR '+name,io.BytesIO(content))
            out=bytearray()
            ftp.retrbinary('RETR '+name,out.extend)
            assert out==content,(name,len(out),len(content))
        for op in ('STOR TEST.BIN','RETR ../ABI.BIN','STOR /BOOT.INI','RETR ..'):
            try:
                with ftp.transfercmd(op): pass
            except ftplib.error_perm as e: assert str(e).startswith('550'),e
            else: raise AssertionError(op)
        with ftp.transfercmd('STOR PART.BIN') as data:
            data.sendall(b'partial'*512)
            data.setsockopt(socket.SOL_SOCKET,socket.SO_LINGER,struct.pack('ii',1,0))
        try: ftp.voidresp()
        except ftplib.error_temp as e: assert str(e).startswith('426'),e
        else: raise AssertionError('interrupted upload published')
        if full:
            try:
                ftp.storbinary('STOR FULL.BIN',io.BytesIO(b'x'*16384))
            except (ConnectionResetError,BrokenPipeError):
                try: ftp.voidresp()
                except ftplib.error_temp: pass
            except ftplib.error_temp: pass
            else: raise AssertionError('full disk accepted upload')
        names=ftp.nlst()
        assert sorted(names)==['COPYING.TXT','EMPTY.BIN','TEST.BIN'],names
        ftp.quit()
    print('FTP OK, disk-full fixture:',full,flush=True)
    return sample

def check(machine,raw=False):
    rm=symbols(ROOT/'bin/resman-network.elf')
    net=symbols(ROOT/'bin/network.elf')
    with tempfile.TemporaryDirectory() as tmp:
        disk=Path(tmp)/'test.img'
        shutil.copyfile(ROOT/'build/connection/system.img',disk)
        part=f'{disk}@@1048576'
        full=not raw and machine=='q35'
        if full:
            listing=subprocess.check_output(['mdir','-i',part,'::/'],env=dict(os.environ,LC_ALL='C'))
            free=int(re.search(rb'([0-9 ]+) bytes free',listing)[1].replace(b' ',b''))
            filler=Path(tmp)/'fill'
            with filler.open('wb') as f: f.truncate(free-72*1024)
            subprocess.run(['mcopy','-i',part,str(filler),'::/FILL.BIN'],check=True)
        backend='user,id=n0,hostfwd=udp:127.0.0.1:18080-10.0.2.15:8080,hostfwd=tcp:127.0.0.1:18080-10.0.2.15:8080,hostfwd=tcp:127.0.0.1:2121-10.0.2.15:2121,hostfwd=tcp:127.0.0.1:50000-10.0.2.15:50000,hostfwd=tcp:127.0.0.1:50001-10.0.2.15:50001,hostfwd=tcp:127.0.0.1:50002-10.0.2.15:50002,hostfwd=tcp:127.0.0.1:50003-10.0.2.15:50003'
        fds=()
        if raw:
            link,device=socket.socketpair()
            fds=(device.fileno(),)
            backend=f'socket,id=n0,fd={fds[0]}'
        args=['qemu-system-i386','-machine',machine,'-accel','tcg','-m','32','-display','none',
              '-serial','none','-monitor','none','-no-reboot',
              '-drive',f'file={disk},format=raw,if=none,id=disk',
              *(['-device','piix3-ide,id=compat'] if machine=='q35' else []),
              '-device','ide-hd,drive=disk,bus='+('compat.0' if machine=='q35' else 'ide.0'),
              '-netdev',backend,'-device','e1000,netdev=n0,mac=52:54:00:12:34:56','-qmp','stdio']
        guest=subprocess.Popen(args,pass_fds=fds,stdin=subprocess.PIPE,stdout=subprocess.PIPE,text=True)
        try:
            assert guest.stdout.readline()
            def qmp(cmd,**kw):
                print(json.dumps(dict(execute=cmd,arguments=kw)),file=guest.stdin,flush=True)
                while True:
                    reply=json.loads(guest.stdout.readline())
                    if 'return' in reply:return
                    if 'error' in reply:raise RuntimeError(reply)
            def word(address):
                path=Path(tmp)/'word'
                qmp('pmemsave',val=address,size=4,filename=str(path))
                return int.from_bytes(path.read_bytes(),'little')
            qmp('qmp_capabilities')
            service=rm['services']
            for _ in range(250):
                if word(service+16) in (2,3):break
                time.sleep(.05)
            assert word(service+16)==2, [hex(word(service+i)) for i in range(0,44,4)]
            task=rm['task']+168*word(service+28)
            base=word(task+28)
            def read(name):return word(base+net[name])
            start=read('timer_wakes')
            time.sleep(1.2)
            print(machine,'ready, timer wakes in 1.2 s:',read('timer_wakes')-start,flush=True)
            assert word(task+4)==4 and read('timer_wakes')-start<=8
            if raw:
                from ipv4_frames import frames
                frames(link,exact)
                print('PASS',machine,'ARP, ICMP and invalid IP checksum',flush=True)
                qmp('quit')
                guest.wait(timeout=4)
                return
            try:
                sample=ftp_test(full)
                forward()
            finally:
                print(machine,'RX TX drop',read('received'),read('sent'),read('dropped'),flush=True)
            assert word(service+16)==2
            print('PASS',machine,flush=True)
            qmp('quit')
            guest.wait(timeout=4)
            assert subprocess.check_output(['mtype','-i',part,'::/SHARE/TEST.BIN'])==sample
            volume=Path(tmp)/'fat.img'
            with disk.open('rb') as src,volume.open('wb') as dst:
                src.seek(1048576)
                shutil.copyfileobj(src,dst)
            subprocess.run(['fsck.fat','-n',str(volume)],check=True)
        finally:
            if raw:
                link.close()
                device.close()
            if guest.poll() is None:guest.terminate();guest.wait(timeout=4)

if __name__=='__main__':
    for model in ('pc','q35'):
        check(model,True)
        check(model)

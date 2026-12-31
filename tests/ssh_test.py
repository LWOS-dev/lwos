"""Loopback-only OpenSSH interoperability tests for disposable LWOS snapshots."""
import contextlib
import ftplib
import io
import os
from pathlib import Path
import select
import subprocess as sp
import sys
import tempfile
import time

KEYS = Path('build/ssh/keys')
HOST = '127.0.0.1'


@contextlib.contextmanager
def guest(machine, cpu='max', graphical=False):
    ports = [2222, 2121, *range(50000, 50004)]
    net = 'user,id=n,restrict=on' + ''.join(f',hostfwd=tcp:{HOST}:{p}-:{p}' for p in ports)
    bus = 'compat.0' if machine == 'q35' else 'ide.0'
    args = ['qemu-system-i386', '-cpu', cpu, '-machine', machine, '-accel', 'tcg',
            '-m', '32', '-snapshot', '-no-reboot', '-drive',
            'file=build/ssh/system.img,format=raw,if=none,id=disk',
            *(['-device', 'piix3-ide,id=compat'] if machine == 'q35' else []),
            '-device', 'ide-hd,drive=disk,bus=' + bus, '-netdev', net,
            '-device', 'e1000,netdev=n']
    if not graphical:
        args += ['-display', 'none', '-monitor', 'stdio', '-serial', 'none']
    with sp.Popen(args, stdin=None if graphical else sp.PIPE,
                  stdout=None if graphical else sp.DEVNULL, env=dict(os.environ, TMPDIR=tempfile.gettempdir())) as qemu:
        try:
            yield qemu
        finally:
            if qemu.poll() is None:
                qemu.terminate()
                qemu.wait(timeout=5)


def ssh(user='admin', key=KEYS/'admin', hosts=KEYS/'known_hosts', shell=False):
    return ['ssh', '-F', '/dev/null', '-tt' if shell else '-T', '-p', '2222',
            '-oBatchMode=yes', '-oIdentitiesOnly=yes', '-oIdentityAgent=none',
            '-oStrictHostKeyChecking=yes', '-oUserKnownHostsFile=' + str(hosts),
            '-oGlobalKnownHostsFile=/dev/null', '-oConnectTimeout=5',
            '-i', str(key), f'{user}@{HOST}']


def command(name='lwos-version', success=True, **kwargs):
    r = sp.run(ssh(**kwargs)+[name], capture_output=True, timeout=12)
    if success:
        assert r.returncode == 0 and r.stdout == b'LWOS D1\n', r
    else:
        assert r.returncode != 0 and not r.stdout, r
    return r.stderr


def prompt(client, expected):
    data = bytearray()
    deadline = time.monotonic()+10
    while not data.endswith(b']$ '):
        assert select.select([client.stdout], [], [], max(0, deadline-time.monotonic()))[0], data
        part = os.read(client.stdout.fileno(), 4096)
        assert part, data
        data.extend(part)
    assert expected in data, data


def local_switch(vm, client):
    # Drive the physical keyboard, observe the session state via SSH.
    def send(key):
        vm.stdin.write(f'sendkey {key} 40\n'.encode())
        vm.stdin.flush()
        time.sleep(.13)
    for ch in 'ghost --session 1':
        send({' ': 'spc', '-': 'minus'}.get(ch, ch))
    send('ret')
    time.sleep(1)
    for hotkey, fg in [('alt-2', 1), ('alt-1', 0)]:
        send(hotkey)
        time.sleep(.4)
        client.stdin.write(b'sessions\r')
        client.stdin.flush()
        prompt(client, f'FG {fg} '.encode())


def exercise(vm):
    command()
    command(user='guest', success=False)
    command(hosts='/dev/null', success=False)
    command('pwd', success=False)
    with tempfile.TemporaryDirectory() as d:
        key = Path(d)/'other'
        sp.run(['ssh-keygen', '-q', '-t', 'ed25519', '-N', '', '-f', key], check=True)
        command(key=key, success=False)
    for abrupt in [True, False]:
        with sp.Popen(ssh(shell=True), stdin=sp.PIPE, stdout=sp.PIPE, stderr=sp.PIPE) as client:
            try:
                prompt(client, b'LWOS CCP')
                if abrupt:
                    client.kill()
                    client.wait()
                    continue
                with ftplib.FTP(timeout=8) as ftp:
                    ftp.connect(HOST, 2121)
                    ftp.login()
                    data = os.urandom(4096)
                    ftp.storbinary('STOR SSH.BIN', io.BytesIO(data))
                    copy = bytearray()
                    ftp.retrbinary('RETR SSH.BIN', copy.extend)
                    assert copy == data
                for line, expected in [(b'pwd', b'\r\n/BIN\r\n'),
                                       (b'echo xy\x7fz', b'\r\nxz\r\n'),
                                       (b'\x1b[A', b'\r\nxz\r\n'),
                                       (b'sessions', b'FG 0 '),
                                       (b'cd /SHARE', b'[/SHARE]'),
                                       (b'ls', b'SSH.BIN'),
                                       (b'/BIN/CAT.EXE /SSH/HOST.KEY', b'\r\n-1\r\n')]:
                    client.stdin.write(line+b'\r')
                    client.stdin.flush()
                    prompt(client, expected)
                local_switch(vm, client)
                out, err = client.communicate(b'exit\r', timeout=8)
                assert client.returncode == 0, (out, err)
            finally:
                if client.poll() is None:
                    client.kill()
    # Force several key exchanges with relatively little application traffic.
    r = sp.run(['ssh', '-oRekeyLimit=1K', '-v', *ssh(shell=True)[1:]],
               input=b'ls\r'*12+b'echo after-rekey\rexit\r',
               capture_output=True, timeout=25)
    assert r.returncode == 0 and b'\r\nafter-rekey\r\n' in r.stdout, (r.stdout[-200:], r.stderr[-800:])
    assert r.stderr.count(b'SSH2_MSG_NEWKEYS received') >= 2
    for _ in range(4):
        command()


if __name__ == '__main__':
    if '--run' in sys.argv:
        with guest('pc', graphical=True) as vm:
            sys.exit(vm.wait())
    for board in ['pc', 'q35']:
        with guest(board) as vm:
            time.sleep(3)
            assert vm.poll() is None
            exercise(vm)
            print('PASS', board, 'SSH, CCP, concurrent FTP, GHOST switch, rekey, reconnect', flush=True)
    with guest('pc', 'max,-rdrand'):
        time.sleep(3)
        with ftplib.FTP(timeout=5) as ftp:
            ftp.connect(HOST, 2121)
            ftp.login()
            assert 'COPYING.TXT' in ftp.nlst()
        command(success=False)
        print('PASS no RDRAND, FTP only')

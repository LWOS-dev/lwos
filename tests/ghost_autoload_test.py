#!/usr/bin/env python3
"""QEMU boot: GUI input handoff, idle, exit, and autoload failure fallback."""
import json
import shutil
import socket
import subprocess
import tempfile
import time
from pathlib import Path

from resman_isr_test import ROOT, symbols

RM = symbols('resman')
GHOST = symbols('external/ghost')


def check_multiwindow(base, qmp, word, memory, wait_for, key):
    layers = base + GHOST['layers']
    focus = base + GHOST['focus_window']
    count = base + GHOST['count']

    def move(x, y):
        for _ in range(30):
            dx = x - word(RM['position'])
            dy = y - word(RM['position'] + 4)
            if not dx and not dy:
                break
            qmp('input-send-event', {'events': [
                {'type': 'rel', 'data': {'axis': axis, 'value': max(-60, min(60, delta))}}
                for axis, delta in [('x', dx), ('y', dy)]]})
            time.sleep(.08)
        else:
            raise AssertionError('mouse did not reach target')

    def button(down):
        qmp('input-send-event', {'events': [
            {'type': 'btn', 'data': {'button': 'left', 'down': down}}]})
        time.sleep(.15)

    def click(x, y):
        move(x, y)
        button(True)
        button(False)

    # i386 TEXT_WINDOW starts with GUI_TEXT_WINDOW and task id.
    def cells(window):
        return memory(window + 24 + 16, 4000)[::2]

    wait_for(lambda: word(count) == 1 and b'[/BIN]' in cells(word(layers)))
    first = word(layers)
    key('n')
    wait_for(lambda: word(count) == 2 and b'[/BIN]' in cells(word(layers + 4)))
    second = word(layers + 4)
    assert word(first + 20) != word(second + 20)
    assert word(first + 24) != word(second + 24)
    assert word(focus) == word(second + 24)
    click(300, 200)
    key('b')
    wait_for(lambda: b'$ b' in cells(second))
    click(35, 150)
    wait_for(lambda: word(layers + 4) == first and word(focus) == word(first + 24))
    click(300, 200)
    key('n')
    wait_for(lambda: b'$ n' in cells(first))
    click(680, 200)
    wait_for(lambda: word(layers + 4) == second and word(focus) == word(second + 24))
    key('c')
    wait_for(lambda: b'$ bc' in cells(second))
    assert b'$ n ' in cells(first) and word(count) == 2
    click(700, 36)
    wait_for(lambda: word(focus) == 0)
    for expected in (3, 4):
        key('n')
        wait_for(lambda: word(count) == expected and word(focus) != 0)
        click(700, 36)
        wait_for(lambda: word(focus) == 0)
    key('n')
    wait_for(lambda: word(base + GHOST['error_message']) != 0)
    assert word(count) == 4
    click(35, 150)
    key('a')
    wait_for(lambda: b'$ na' in cells(first))
    # Drag the front CCP over other windows. Compare the preview with the
    # original pixels, including gaps and the adjacent scanline.
    fb = word(base + GHOST['fb'])
    pitch = word(base + GHOST['pitch'])

    def sample():
        return [word(fb + y*pitch + x*4) for y in (128, 129) for x in range(256, 264)]

    move(100, 60)
    button(True)
    wait_for(lambda: word(base + GHOST["drag"]) == first)
    original = sample()
    move(180, 140)
    expected = [pixel ^ 0xffffff if i < 4 else pixel for i, pixel in enumerate(original)]
    wait_for(lambda: sample() == expected)
    assert (word(first), word(first + 4)) == (16, 48)
    key('esc')
    wait_for(lambda: sample() == original)
    button(False)
    assert (word(first), word(first + 4)) == (16, 48)
    assert word(focus) == word(first + 24)
    move(100, 60)
    button(True)
    wait_for(lambda: word(base + GHOST["drag"]) == first)
    move(180, 140)
    wait_for(lambda: sample() == expected)
    move(word(base + GHOST['fb_w']) - 1, word(base + GHOST['fb_h']) - 1)
    wait_for(lambda: sample() == original)
    button(False)
    edge = (word(base + GHOST['fb_w']) - 648, word(base + GHOST['fb_h']) - 428)
    wait_for(lambda: (word(first), word(first + 4)) == edge)
    move(400, 300)
    assert (word(first), word(first + 4)) == edge
    assert word(focus) == word(first + 24)
    # The rightmost title button captures the press independently of dragging.
    x, y = edge[0] + 634, edge[1] + 14
    move(x, y)
    button(True)
    wait_for(lambda: word(base + GHOST["pressed_close"]) == first)
    move(x - 40, y)
    button(False)
    wait_for(lambda: word(base + GHOST["pressed_close"]) == 0)
    assert word(count) == 4 and (word(first), word(first + 4)) == edge
    move(x, y)
    button(True)
    wait_for(lambda: word(base + GHOST["pressed_close"]) == first)
    key('esc')
    wait_for(lambda: word(base + GHOST["pressed_close"]) == 0)
    button(False)
    assert word(count) == 4 and word(focus) == word(first + 24)
    click(x, y)
    wait_for(lambda: word(count) == 3 and word(focus) == 0)
    assert b'$ bc' in cells(second)

    # Reuse the freed slot and dismiss a naturally exited CCP.
    key('n')
    wait_for(lambda: word(count) == 4 and word(focus) != 0)
    replacement = word(layers + 12)
    for character in ('e', 'x', 'i', 't', 'ret'):
        key(character)
    wait_for(lambda: word(replacement + 32) == 5)
    click(word(replacement) + 634, word(replacement + 4) + 14)
    wait_for(lambda: word(count) == 3)
    click(700, 36)
    wait_for(lambda: word(focus) == 0)


def check(machine, scenario):
    RM = symbols('resman-service' if scenario == 'service' else 'resman')
    with tempfile.TemporaryDirectory(prefix='lwcnc-autoload-') as directory:
        work = Path(directory)
        disk = work / 'disk.img'
        shutil.copyfile(ROOT / 'lwcnc.img', disk)
        partition = f'{disk}@@{2048 * 512}'
        if scenario == 'service':
            for source, dest in [('bin/resman-service.bin','RESMAN.BIN'),
                                 ('build/tests/service_probe.exe','SVC.EXE')]:
                subprocess.run(['mcopy','-o','-i',partition,str(ROOT/source),'::/'+dest],check=True)
        if scenario == 'missing':
            subprocess.run(['mdel', '-i', partition, '::/GHOST.EXE'], check=True)
        elif scenario in ('invalid', 'return', 'ipc'):
            source = ROOT / 'fsroot/TEST.EXE'
            if scenario == 'ipc':
                source = ROOT / 'build/tests/ipc_probe.exe'
            if scenario == 'invalid':
                source = work / 'invalid.exe'
                source.write_bytes(bytes(128))
            subprocess.run(['mcopy', '-o', '-i', partition, str(source),
                            '::/GHOST.EXE'], check=True)

        if scenario == 'text-conflict':
            source = work/'text-conflict.exe'
            data = bytearray((ROOT/'bin/external/textdemo.exe').read_bytes())
            data[8:12] = (0x18).to_bytes(4, 'little')
            source.write_bytes(data)
            subprocess.run(['mcopy', '-o', '-i', partition, str(source),
                            '::/TEXTDEMO.EXE'], check=True)

        sock = work / 'qmp.sock'
        guest = subprocess.Popen([
            'qemu-system-i386', '-machine', machine, '-accel', 'tcg', '-m', '32',
            '-display', 'none', '-serial', 'none', '-monitor', 'none', '-no-reboot',
            '-drive', f'file={disk},format=raw,if=none,id=disk',
            *(['-device', 'piix3-ide,id=compat'] if machine == 'q35' else []),
            '-device', 'ide-hd,drive=disk,bus=' +
            ('compat.0' if machine == 'q35' else 'ide.0'),
            '-boot', 'c', '-qmp', f'unix:{sock},server=on,wait=off'],
            stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
        try:
            for _ in range(100):
                if sock.exists():
                    break
                if guest.poll() is not None:
                    raise RuntimeError(guest.stderr.read().decode())
                time.sleep(.05)
            with socket.socket(socket.AF_UNIX) as connection:
                connection.settimeout(5)
                connection.connect(str(sock))
                stream = connection.makefile('rwb')
                stream.readline()

                def qmp(command, arguments=None):
                    stream.write((json.dumps({'execute': command,
                                              'arguments': arguments or {}}) + '\n').encode())
                    stream.flush()
                    while True:
                        reply = json.loads(stream.readline())
                        if 'return' in reply:
                            return reply['return']
                        if 'error' in reply:
                            raise RuntimeError(reply)

                def memory(address, size):
                    path = work / 'ram'
                    qmp('pmemsave', {'val': address, 'size': size, 'filename': str(path)})
                    return path.read_bytes()

                def word(address):
                    return int.from_bytes(memory(address, 4), 'little')

                def state(task_id):
                    return word(RM['task'] + task_id * 168 + 4)

                def screen():
                    return memory(0xb8000, 4000)[::2].decode('ascii', 'replace')

                def wait_for(predicate):
                    deadline = time.monotonic() + 12
                    while time.monotonic() < deadline:
                        if predicate():
                            return
                        if guest.poll() is not None:
                            raise RuntimeError(guest.stderr.read().decode())
                        time.sleep(.05)
                    raise AssertionError((scenario, screen()))

                def key(name):
                    qmp('send-key', {'keys': [{'type': 'qcode', 'data': name}],
                                     'hold-time': 40})
                    time.sleep(.15)

                qmp('qmp_capabilities')
                if scenario in ('normal', 'text', 'text-conflict', 'multiwindow', 'service'):
                    wait_for(lambda: word(RM['keyboard_owner']) == 1 and state(0) == 4)
                    wait_for(lambda: state(1) in (2, 3, 4))
                    assert memory(RM['task'] + 168 + 8, 10) == b'GHOST.EXE\0'
                    base = word(RM['task'] + 168 + 28)

                    def pointer_visible():
                        fb = word(base + GHOST['fb'])
                        pitch = word(base + GHOST['pitch'])
                        x, y = word(RM["position"]), word(RM["position"]+4)
                        return fb and pitch and word(fb+(y+1)*pitch+(x+1)*4)==0xffffff

                    wait_for(pointer_visible)
                    x, y = word(RM['position']), word(RM['position']+4)
                    qmp('input-send-event', {'events': [
                        {'type':'rel', 'data':{'axis':'x', 'value':20}},
                        {'type':'rel', 'data':{'axis':'y', 'value':10}}]})
                    wait_for(lambda: word(RM['position']) == x+20 and
                             word(RM['position']+4) == y+10)
                    wait_for(pointer_visible)
                    wait_for(lambda: state(1) in (2, 3, 4))
                    for _ in range(12):
                        if word(RM["position"] + 4) < 48:
                            break
                        qmp("input-send-event", {"events": [
                            {"type": "rel", "data": {"axis": "y", "value": -60}}]})
                        time.sleep(.08)
                    assert word(RM["position"] + 4) < 48
                    qmp('input-send-event', {'events': [
                        {'type':'btn', 'data':{'button':'left', 'down':True}}]})
                    wait_for(lambda: word(RM['buttons']) & 1)
                    qmp('input-send-event', {'events': [
                        {'type':'btn', 'data':{'button':'left', 'down':False}}]})
                    wait_for(pointer_visible)
                    wait_for(lambda: not (word(RM['buttons']) & 1))
                    wait_for(lambda: state(1) in (2, 3, 4))
                    if scenario == 'text-conflict':
                        baseline = memory(0x300000, 0x20000)
                        key('t')
                        wait_for(lambda: state(1) == 4)
                        assert state(2) == 0, 'conflicting flags published a task'
                        assert word(base+GHOST['demo_id']) == 0
                        assert memory(0x300000,0x20000) == baseline, 'failed load leaked'
                    if scenario == 'text':
                        baseline = memory(0x300000, 0x20000)
                        previous_window = 0
                        for cycle in range(3):
                            key('t')
                            wait_for(lambda: state(2) == 4)
                            snap = base + GHOST['snapshot']
                            focus = base + GHOST['focus_window']
                            wait_for(lambda: word(focus) != 0 and word(snap+8) == 4)
                            window = word(focus)
                            assert window == word(snap)
                            def caption():
                                return memory(snap+4016,256).split(b'\0',1)[0]
                            def caption_rendered(text, focused):
                                font=(ROOT/'resource/vgafont.bin').read_bytes()
                                expected=bytearray()
                                background=0x80 if focused else 0x555555
                                for gy in range(16):
                                    for ch in text:
                                        bits=font[ch*16+gy]
                                        for gx in range(8):
                                            expected.extend((0xffffff if bits&(128>>gx) else background).to_bytes(4,'little'))
                                fb,pitch=word(base+GHOST['fb']),word(base+GHOST['pitch'])
                                raw=memory(fb+54*pitch,16*pitch)
                                actual=b''.join(raw[y*pitch+96:y*pitch+96+len(text)*32] for y in range(16))
                                return actual==expected
                            wait_for(lambda: caption()==b'/TEXTDEMO.EXE')
                            wait_for(lambda: caption_rendered(b'/TEXTDEMO.EXE',True))
                            key('f2')
                            wait_for(lambda: caption()==b'TEXTDEMO - custom caption')
                            wait_for(lambda: caption_rendered(b'TEXTDEMO - custom caption',True))
                            key('c')
                            key('t')
                            key('esc')
                            assert state(1) != 5 and state(2) == 4
                            wait_for(lambda: memory(snap+16+3*160,4)[::2] == b'ct')

                            def click(x, y):
                                ox, oy = word(RM['position']), word(RM['position']+4)
                                qmp('input-send-event', {'events': [
                                    {'type':'rel', 'data':{'axis':'x', 'value':x-ox}},
                                    {'type':'rel', 'data':{'axis':'y', 'value':y-oy}}]})
                                wait_for(lambda: word(RM['position']) == x and
                                         word(RM['position']+4) == y)
                                qmp('input-send-event', {'events': [
                                    {'type':'btn', 'data':{'button':'left', 'down':True}}]})
                                time.sleep(.1)
                                qmp('input-send-event', {'events': [
                                    {'type':'btn', 'data':{'button':'left', 'down':False}}]})

                            click(700, 500)
                            wait_for(lambda: word(focus) == 0)
                            wait_for(lambda: memory(snap+16+160,20)[::2] == b'UNFOCUSED ')
                            key('a')
                            assert memory(snap+16+3*160,6)[::2] == b'ct '
                            click(650, 60)
                            wait_for(lambda: word(focus) == window)
                            wait_for(lambda: memory(snap+16+160,20)[::2] == b'FOCUSED   ')
                            key('b')
                            wait_for(lambda: memory(snap+16+3*160,6)[::2] == b'ctb')
                            key('ret')
                            wait_for(lambda: state(2) == 5)
                            wait_for(lambda: word(focus) == 0)
                            assert word(RM['task'] + 2*168 + 52) == 42
                            snap = base + GHOST['snapshot']
                            wait_for(lambda: word(snap+4) == 2 and word(snap+8) == 5)
                            window = word(snap)
                            assert window > previous_window
                            previous_window = window
                            assert caption()==b'TEXTDEMO - custom caption'
                            wait_for(lambda: caption_rendered(b'TEXTDEMO - custom caption',False))
                            cells = memory(snap+16, 4000)
                            assert cells[::2].startswith(b'HELLO FROM TEXTDEMO')
                            assert cells[24*160::2].startswith(b'80 columns x 25 lines.')
                            # Compare the whole client area against the bundled font,
                            # including the bottom row and all background colors.
                            font = (ROOT/'resource/vgafont.bin').read_bytes()
                            palette = [0,0xaa,0xaa00,0xaaaa,0xaa0000,0xaa00aa,
                                       0xaa5500,0xaaaaaa,0x555555,0x5555ff,0x55ff55,
                                       0x55ffff,0xff5555,0xff55ff,0xffff55,0xffffff]
                            expected = bytearray()
                            for row in range(25):
                                for gy in range(16):
                                    for col in range(80):
                                        char, attr = cells[(row*80+col)*2:(row*80+col)*2+2]
                                        bits = font[char*16+gy]
                                        for gx in range(8):
                                            color = palette[(attr&15) if bits&(128>>gx) else (attr>>4)]
                                            expected.extend(color.to_bytes(4, 'little'))
                            def rendered():
                                fb, pitch = word(base+GHOST['fb']), word(base+GHOST['pitch'])
                                raw = memory(fb+72*pitch, 400*pitch)
                                actual = b''.join(raw[y*pitch+80:y*pitch+80+2560] for y in range(400))
                                return actual == expected
                            wait_for(rendered)
                            if cycle == 0:
                                qmp('screendump', {'filename': str(ROOT/'build/text-window.ppm')})
                            key('c')
                            wait_for(lambda: state(2) == 0 and state(1) == 4)
                            assert memory(0x300000,0x20000) == baseline, 'text lifecycle leak'
                        # Host exit also closes a retained child window.
                        key('t')
                        wait_for(lambda: state(2) == 4)
                        # Unfocus without closing: host exit must kill/reap a waiter.
                        click(700, 500)
                        wait_for(lambda: word(focus) == 0)
                    if scenario == 'multiwindow':
                        check_multiwindow(base, qmp, word, memory, wait_for, key)
                    if scenario == 'service':
                        import struct
                        def rows():
                            return list(struct.iter_unpack('<16sIIiIIII',memory(RM['services'],44*13)))
                        def settled():
                            r=rows()
                            return r[1][1]==2 and not r[7][4] and r[10][1]==5 and not r[10][4]
                        try:
                            wait_for(settled)
                        finally:
                            r=rows()
                            print(machine, [(x[0].rstrip(bytes(1)),*x[1:]) for x in r],flush=True)
                        assert sum(memory(RM['task']+168*j+8,7)==b'SVCMGR\0'
                                   for j in range(2,20))==1
                        assert [x[1] for x in r]==[2,2,2,3,4,3,4,3,4,3,5,3,4]
                        assert r[2][6]<r[0][6]<r[1][6] and r[1][5]>=r[0][5]+500
                        assert r[3][2:4]==(1,-7) and r[5][2:4]==(4,17)
                        assert r[7][2:4]==r[11][2:4]==(3,-8)
                        assert r[9][2:4]==(5,23) and r[10][2:4]==(6,-2)
                        assert all(r[j][2]==6 and not r[j][4] for j in (4,6,8,12))
                        assert sum(state(j)==5 and word(RM['task']+168*j+52)==42
                                   for j in range(2,20))==2
                        assert all(state(r[j][4])==4 for j in (0,1,2,11))
                    key('a')
                    assert state(0) == 4, 'monitor consumed GUI input'
                    assert word(RM['keyboard_owner']) == 1
                    key('esc')
                    wait_for(lambda: state(1) == 5 and word(RM['keyboard_owner']) == 0)
                    assert word(RM['task'] + 168 + 52) == 0
                    if scenario == 'multiwindow':
                        assert all(state(i) == 0 for i in range(2, 6))
                    if scenario == 'text':
                        assert state(2) == 0, 'host exit leaked child'
                elif scenario in ('return', 'ipc'):
                    wait_for(lambda: state(1) == 5)
                    result = word(RM['task'] + 168 + 52)
                    assert result == 42, (scenario, result - 2**32 if result >= 2**31 else result)
                    assert word(RM['keyboard_owner']) == 0
                else:
                    wait_for(lambda: state(0) == 4 and state(63) == 3)
                    result = int.from_bytes(memory(RM['ghost_autoload_result'], 4),
                                            'little', signed=True)
                    # Existing image_load reports -2 for a bad LWP magic.
                    assert result == (-7 if scenario == 'missing' else -2), result
                    assert state(1) == 0, 'failed load published a task'
                    assert word(RM['keyboard_owner']) == 0

                assert word(RM["input_enabled"]) == 1, "HID lifetime follows GUI"
                # The existing monitor startup alarm waits for one key.
                wait_for(lambda: state(0) == 4)
                key('a')
                wait_for(lambda: 'FILE EXPLORER' in screen())
                # With monitor blocked and no GUI task left, idle must run.
                wait_for(lambda: state(0) == 4 and state(63) == 3)
                key('tab')
                assert 'FILE EXPLORER' in screen()
                print(f'PASS: {machine} {scenario}: autoload/input/monitor/idle', flush=True)
                qmp('quit')
                guest.wait(timeout=3)
        finally:
            if guest.poll() is None:
                guest.terminate()
                guest.wait(timeout=3)


if __name__ == '__main__':
    for machine in ('pc', 'q35'):
        for scenario in ('normal', 'multiwindow', 'return', 'missing', 'invalid'):
            check(machine, scenario)

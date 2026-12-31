"""Use shared TTY QMP fixture to inspect the live session table and display."""
import time
from ghost_restart_test import symbols

def exercise(machine, rm, word, memory, cells, command, key, image, qmp, wait_for, missing):
    def switch(n):
        qmp('send-key',keys=[{'type':'qcode','data':k} for k in ('alt',str(n+1))],
            **{'hold-time':35})
        time.sleep(.24)
        wait_for(lambda: not word(rm["frozen"]))
    def owner():
        return word(rm['keyboard_owner'])
    def state():
        return word(rm['last']+4)
    def task(i):
        return rm['task']+i*168
    def debug():
        print(machine,'owner',owner(),'status',memory(rm['last'],20).hex(),
              'consoles',memory(rm['consoles']+96,20).hex(),
              'tasks',[word(task(i)+4) for i in range(9)],'tty',b' '.join(cells().split())[:600],flush=True)
    try:
        command('ghost --session 1')
        wait_for(lambda: b'GHOST request 1' in cells())
        if missing=='stall':
            wait_for(lambda: state()==3)
            command('pwd')
            assert state()==3 and b'/BIN ' in cells()
            wait_for(lambda: state()==5 and not word(rm['retiring']))
            assert owner()==1 and word(rm['last']+16)==2**32-8
            command('ghost --session 2')
            wait_for(lambda: state()==4)
            qmp('send-key',keys=[{'type':'qcode','data':k} for k in ('alt_r','3')])
            wait_for(lambda: owner()!=1)
            wait_for(lambda: owner()==1 and state()==5 and not word(rm['retiring']))
            assert word(rm['last']+16)==2**32-8
            command('ghost --session 4')
            wait_for(lambda: state()==4)
            switch(4)
            wait_for(lambda: word(rm['painting'])!=0)
            switch(0)
            assert owner()==word(rm['ghost']) and word(rm['consoles']+96)==4
            wait_for(lambda: not word(rm['painting']))
            switch(0)
            wait_for(lambda: owner()==1)
            wait_for(lambda: state()==6)
            return
        if missing:
            wait_for(lambda: state()==5)
            assert owner()==1 and not word(rm['ghost'])
            command('pwd')
            wait_for(lambda: b'/BIN ' in cells())
            return
        wait_for(lambda: state()==4)
        desktop=word(rm['ghost'])
        assert owner()==1 and desktop>1
        key('x')
        before=cells()
        tty=image()
        switch(7)
        assert owner()==1 and cells()==before
        switch(1)
        wait_for(lambda: owner()==desktop and image()!=tty)
        ghost=symbols('external/ghost.elf')
        base=word(task(desktop)+28)
        count=base+ghost['count']
        key('n')
        wait_for(lambda: word(count)==2)
        key('p')
        assert cells()==before
        # A key and button pressed on the desktop must not leak to TTY.
        def held(down):
            qmp('input-send-event',events=[
                {'type':'key','data':{'down':down,'key':{'type':'qcode','data':'v'}}},
                {'type':'btn','data':{'button':'left','down':down}}])
        held(True)
        wait_for(lambda: word(rm['buttons'])&1)
        switch(0)
        held(True)
        held(False)
        time.sleep(.1)
        assert cells()==before
        wait_for(lambda: owner()==1 and image()==tty)
        assert cells()==before
        switch(1)
        assert word(count)==2 and owner()==desktop
        switch(0)
        key('backspace')
        command('sessions')
        wait_for(lambda: b'GHOST READY SLOT 1' in cells())
        switch(1)
        # Click desktop background to release window focus.
        qmp('input-send-event',events=[{'type':'rel','data':{'axis':'x','value':-1500}},
                                       {'type':'rel','data':{'axis':'y','value':-1500}}])
        time.sleep(.1)
        for down in (True,False):
            qmp('input-send-event',events=[{'type':'btn','data':{'button':'left','down':down}}])
            time.sleep(.1)
        key('esc')
        wait_for(lambda: owner()==1 and state()==6 and not word(rm['retiring']))
        assert word(task(desktop)+4)==0
        for slot in (7,0):
            command('ghost --session '+str(slot))
            wait_for(lambda: state()==4)
            desktop=word(rm['ghost'])
            if slot:
                assert owner()==1
                switch(slot)
            wait_for(lambda: owner()==desktop)
            assert word(rm['consoles']+96)==slot
            saved=cells()
            key('z')
            switch(0)
            if slot:
                assert owner()==1
                switch(slot)
            assert owner()==desktop and cells()==saved
            key('esc')
            wait_for(lambda: state()==6 and owner()==1 and not word(rm['retiring']))
            assert cells()==saved
        command('pwd')
        wait_for(lambda: b'/BIN ' in cells())
        command('p05')
        for c in 'draft': key(c)
        wait_for(lambda: b'[/BIN]$ draft' in cells())
        saved=cells()
        original=image()
        wait_for(lambda: owner()>1 and not word(rm['frozen']))
        key('n')
        key('z')
        assert cells()==saved
        wait_for(lambda: owner()==1 and not word(rm['retiring']) and image()==original)
        assert cells()==saved and word(rm['last']+16)==2**32-128
        for _ in 'draft': key('backspace')
        command('p05')
        wait_for(lambda: owner()>1 and not word(rm['handle']))
        key('esc')
        wait_for(lambda: not owner())
        key('a')
        wait_for(lambda: b'FILE EXPLORER' in memory(0xb8000,4000)[::2])
    except Exception:
        debug()
        raise

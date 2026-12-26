"""Observe all three local control views without using the physical seat."""
import collections, json, os, re, signal, subprocess as sp, sys, tempfile
from pathlib import Path

def inspect(binary,mode,names,tmp):
    Path(tmp,"notes").mkdir(mode=0o700)
    with sp.Popen([binary,mode],cwd=tmp,
            env=dict(os.environ,HOME=tmp),stdin=sp.PIPE,stdout=sp.PIPE,text=True) as child:
        def send(command):
            print(command,file=child.stdin,flush=True)
        def wait(prefix):
            for _ in range(128):
                row=child.stdout.readline().rstrip()
                assert row and (row!='refused' or prefix=='refused'),(name,prefix,row)
                if row.startswith(prefix): return row
            raise AssertionError(prefix)
        try:
            name='startup'
            assert {int(wait("frame ").split()[1]) for _ in range(4)}=={1,2,3,4}
            totals=collections.Counter()
            for wid,name in enumerate(names,1):
                send('open '+name)
                if wid>4: wait(f'frame {wid} ')
                send('ui tree')
                ui=json.loads(wait('{'))
                nodes=ui['controls']
                assert ui['window']==wid and ui['generation']>0
                assert ui['frame'].startswith(str(ui['generation'])+'.')
                assert len(nodes)==len({n['id'] for n in nodes})>0
                for n in nodes:
                    x,y,w,h=n['bounds']
                    assert w>0 and h>0 and x>=0 and y>=0 and x+w<=1280 and y+h<=800,(name,n)
                    assert n['name'] and type(n['enabled'])==type(n['click'])==bool
                    assert not n['click'] or n['enabled']
                    role=n['role']
                    if role in ('tab','row','checkbox'): assert type(n['selected'])==bool
                    if role=='checkbox': assert type(n['checked'])==bool
                    if 'value' in n: assert mode=='--virtual' and name=='DeskCalc'
                    totals[role]+=1
                if name in {'StyledEdit','Notes','People','Terminal','DeskCalc','Tracker','Tasks','Logs','Updates'}:
                    assert nodes[0]['role']=='field' and nodes[0]['enabled'],name
                if name=='Updates':
                    button=next(n for n in nodes if n['name']=='Update')
                    assert button['role']=='button' and not button['enabled'] and not button['click']
                    send(f"click {ui['frame']} Update")
                    wait('refused')
                send('keyboard tree')
                assert wait('keyboard ')==f'keyboard window {wid} {name}'
                wait('end')
                send('mouse tree')
                mouse=wait('mouse ').split()
                assert len(mouse)==4 and mouse[3]=='0'
                assert wait('window ')==f'window {wid} {name}'
                for target in ('Titlebar','Close','Zoom','ResizeSE'):
                    _,x,y,w,h,label=wait('target ').split()
                    assert label==target and int(x)>=0 and int(y)>=0 and int(w)>0 and int(h)>0
                assert wait('ticket ').split()[1].startswith(str(ui['generation'])+'.')
                wait('end')
                print(mode,name,len(nodes),','.join(sorted({n['role'] for n in nodes})),flush=True)
                send('close')
                wait(f'closed {wid}')
            send('return')
            assert child.wait(timeout=5)==0
            print(mode,len(names),'windows',sum(totals.values()),dict(totals))
        finally:
            if child.poll() is None: child.kill()

if __name__=="__main__":
    assert os.geteuid()!=0
    signal.signal(signal.SIGALRM,lambda *_:sys.exit("local control audit timed out"))
    signal.alarm(80)
    apps=re.findall(r'^\s*X\([A-Z]+,"([^"]+)"\)',Path(sys.argv[2]).read_text(),re.M)
    assert len(apps)==27
    for profile in ('--headless','--virtual'):
        with tempfile.TemporaryDirectory() as tmp:
            inspect(Path(sys.argv[1]).resolve(),profile,apps,tmp)

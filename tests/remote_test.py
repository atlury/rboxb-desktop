"""Run with rbd-view and optionally rbd-link for the pinned SSH channel tests."""
import asyncio, contextlib, os, signal, socket, struct, subprocess as sp, sys, tempfile, wave
from pathlib import Path
from types import SimpleNamespace

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"platform"))
import remote as m

def reject(f,*args):
    try: f(*args)
    except (OSError,ValueError): return
    raise AssertionError("expected refusal")

def workspace(red):
    def rect(op,w,h):
        return struct.pack("<B4I4H4BIH",op,1048576,1048576,1048576+w,1048576+h,
                           0,0,w,h,red if op==1 else 0,22,33,255,0,0)
    shell=b"RBV1"+struct.pack("<HH",1280,800)+rect(10,1280,800)+rect(12,2,2)+b"\0"
    slot=b"RBV1\x02\0\x02\0"+rect(1,2,2)+b"\0"
    return b"RBS1"+block(shell)+block(slot)

def block(b): return struct.pack("<I",len(b))+b

def replay(exe):
    a,b=workspace(11),workspace(44)
    old,new=map(m.components,(a,b))
    patch=m.delta(old,new)
    assert len(patch)<len(b) and m.restore(old,patch)==b
    assert m.restore(new,m.delta(new,old))==a
    for i in range(len(patch)):
        if i!=m.EDIT.size: reject(m.restore,old,patch[:i])
    for args in [(3,44,0,0),(0,44,44,0),(255,1,1,42),(1,0,0,m.MAX)]:
        reject(m.restore,old,m.EDIT.pack(*args))
    for v in (b"{}",b'{"window":1}',b"aa"+bytes(100)):
        assert m.restore([v],m.delta([v],[b"ab"]),True)==b"ab"
    for raw in [b"return",b"pointer 1280 1",b"key a\nreturn",b"pointer 1 800",b"key \0",b"capture",b"key "+bytes(96)]:
        reject(m.command,raw)
    assert m.command(b"pointer 1279 799")==b"pointer 1279 799\n"
    frames=[sp.check_output([exe],input=x,timeout=5) for x in (a,b)]
    assert frames[0]!=frames[1] and all(len(x)==4096000 for x in frames)
    wire=b"RBF1"+block(a)+block(b)
    assert sp.check_output([exe],input=wire,timeout=5)==b"".join(frames)
    for tail in [b"",block(a)[:-1],b"\x01\0",block(a[8:]),struct.pack("<I",m.MAX+1)]:
        p=sp.run([exe],input=b"RBF1"+tail,stdout=sp.PIPE,timeout=4)
        assert p.returncode==1 and not p.stdout
    with tempfile.TemporaryDirectory() as tmp:
        d=Path(tmp)
        audio=d/"Clip.wav"
        with wave.open(str(audio),"wb") as f:
            f.setparams((2,2,48000,0,"NONE",""))
            f.writeframes(bytes(m.PCM))
        rgb=d/"Clip.rgb"
        rgb.write_bytes(bytes(m.RGB))
        for p in (audio,rgb): p.chmod(0o600)
        assert list(m.clip(d))==[bytes(m.PCM+m.RGB)]
        rgb.write_bytes(bytes(m.RGB-1))
        reject(next,m.clip(d))
        rgb.unlink()
        rgb.symlink_to(audio)
        reject(next,m.clip(d))

async def protocol():
    # Cancel a reader with more than asyncio's pipe buffer outstanding.
    async with m.child(sys.executable,"-c","import os;os.write(1,bytes(4000000))"):
        await asyncio.sleep(.1)
    # The virtual compositor emits one screen followed by at most one tree.
    image=workspace(1)
    screen=b"screen rbs1 %d\n"%len(image)+image
    tree=b'{"window":1}\n'
    for data in (screen+screen,screen+tree+tree,tree,screen+tree+b'end\n'):
        source=asyncio.StreamReader()
        source.feed_data(data)
        source.feed_eof()
        s=m.Session(None,SimpleNamespace(stdout=source,stdin=None),None,None)
        response=s.pending=asyncio.get_running_loop().create_future()
        try: await s.events()
        except ValueError: assert not response.done() and data!=screen+tree+b'end\n'
        except EOFError: assert response.result()==(image,tree.strip())
    # Closing a view cancels the producer without granting input.
    stream=asyncio.StreamReader()
    stream.feed_data(m.U32.pack(1)+b"S")
    stream.feed_eof()
    s=m.Session(SimpleNamespace(control=False,media="live"),SimpleNamespace(stdin=None),stream,None)
    s.producer=SimpleNamespace(close=lambda:closed.append(True))
    closed=[]
    with contextlib.suppress(asyncio.IncompleteReadError): await s.control()
    assert closed==[True] and s.dismissed
    for tag,data in [(b"C",b"key x"),(b"A",m.U32.pack(0)),(b"J",m.U32.pack(0)),(b"P",b"")]:
        stream=asyncio.StreamReader()
        stream.feed_data(m.U32.pack(1+len(data))+tag+data)
        stream.feed_eof()
        s=m.Session(SimpleNamespace(control=False,media=None),SimpleNamespace(stdin=None),stream,None)
        try: await s.control()
        except ValueError: pass
        else: raise AssertionError(tag)

def link(exe):
    seeds=[os.urandom(32) for _ in range(3)]
    pub=[sp.check_output([exe,"public"],input=seed,timeout=5) for seed in seeds]
    assert all(len(k)==1952 for k in pub)
    for pins in [(1,0),(2,0),(1,2),(0,0)]:
        with contextlib.ExitStack() as stack:
            pair=socket.socketpair()
            peers=[]
            for i,s in enumerate(pair):
                with s:
                    p=stack.enter_context(sp.Popen([exe,("server","client")[i]],pass_fds=(s.fileno(),),
                                                    stdin=sp.PIPE,stdout=sp.PIPE))
                    stack.callback(p.kill)
                    p.stdin.write(seeds[i]+pub[pins[i]]+m.U32.pack(s.fileno()))
                    p.stdin.flush()
                    peers.append(p)
            if pins==(1,0):
                assert all(p.stdout.read(4)==b"RBD1" for p in peers)
                for i in range(8):
                    d=os.urandom(8000)
                    peers[i%2].stdin.write(d)
                    peers[i%2].stdin.flush()
                    assert peers[1-i%2].stdout.read(len(d))==d
                peers[0].stdin.close()
                assert all(p.wait(5)==0 for p in peers)
            else:
                assert all(p.wait(5)!=0 and not p.stdout.read() for p in peers)
    print("SSH subsystem verified bidirectionally, rejected both pin mismatches and self-pin")

async def ordered_output():
    class Delayed:
        busy=False
        def write(self,data):
            assert not self.busy
            self.busy=True
            sent.append(data)
        async def drain(self):
            await asyncio.sleep(0)
            self.busy=False
    sent=[]
    stream=m.Output(Delayed())
    await asyncio.gather(*(m.send(stream,k) for k in [b"F",b"M",b"Q"]))
    assert [p[4:] for p in sent]==[b"F",b"M",b"Q"]

signal.alarm(45)
asyncio.run(ordered_output())
replay(sys.argv[1])
asyncio.run(protocol())
print("Remote replay, delta, read-only, media and protocol checks passed")
if len(sys.argv)==3: link(sys.argv[2])

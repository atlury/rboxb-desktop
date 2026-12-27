"""Exercise real rbd-stream processes. Optional local playback uses only silence."""
from contextlib import ExitStack, contextmanager
import os, select, socket, struct, subprocess as sp, sys, tempfile, time
from pathlib import Path

stream=Path(sys.argv[1]).resolve()
def pack(body):
    return struct.pack('<I',len(body))+body

pic=b'RBA1'+struct.pack('<HH',64,32)+bytes([5,33,51,255])*(64*32)
def media(at,pcm,video=pic):
    return pack(b'RBM1'+struct.pack('<II',at,len(pcm)//4)+pcm+video)

def invoke(argv,source,success=True):
    r=sp.run([stream,*argv],input=source,capture_output=True,timeout=10)
    assert r.returncode==(0 if success else 1),(argv,r.returncode,r.stderr)
    return r.stdout

def blocked_error():
    # The final error path shares stderr with the metadata channel.
    rd,wr=os.pipe()
    try:
        os.set_blocking(wr,False)
        try:
            for _ in range(512): os.write(wr,bytes(4096))
        except BlockingIOError: pass
        else: raise AssertionError("could not fill test pipe")
        os.set_blocking(wr,True)
        p=sp.run([stream,"local"],input=b"",stdout=sp.PIPE,stderr=wr,timeout=3)
        assert p.returncode==1 and not p.stdout and os.get_blocking(wr)
    finally:
        os.close(rd)
        os.close(wr)

def hd_drawing(w,h):
    def op(kind,coords,color):
        fixed=kind in (7,8)
        return struct.pack("<B4I4H4sIH",kind,*(v*(256 if fixed else 1)+1048576 for v in coords),
                           0,0,w,h,color,384 if fixed else 0,0)
    base=b"RBV1"+struct.pack("<HH",w,h)+op(1,[0,0,w,h],bytes([0,0,0,255]))
    blue=bytes([0,0,255,255])
    red=bytes([255,0,0,255])
    data=base+op(8,[w-10,h-1,w-4,h-1],blue)+op(7,[w-1,h-1,0,0],red)+b"\0"
    out=invoke(["local"],pack(data))
    assert len(out)==12+4*w*h and out[-4:]==red and out[-28:-24]==blue

def connection(data,av=True,client=True,policy='exact',valid=True):
    with socket.socket() as sock:
        sock.bind(('127.0.0.1',0))
        port=str(sock.getsockname()[1])
    def launch(cmd,side,flag,source=sp.DEVNULL):
        opts=[stream,side,'127.0.0.1',port,*cmd]
        if flag: opts.append('--av')
        return sp.Popen(['sh','-ec','exec "$@" 3<'+side+'.seed 4<'+('host' if side=='view' else 'view')+'.pub','sh',*opts],
                        stdin=source,stdout=sp.PIPE,stderr=sp.PIPE)
    if data is None:
        host=launch(['private','--stats'],'host',av,sp.PIPE)
    else:
        Path('input').write_bytes(data)
        with open('input','rb') as src: host=launch(['private','--stats'],'host',av,src)
    viewer=None
    try:
        time.sleep(.2)
        viewer=launch([policy],'view',client)
        if data is None:
            host.stdin.write(pack(pic))
            host.stdin.flush()
            import select
            assert select.select([viewer.stdout],[],[],5)[0]
            assert viewer.stdout.read(len(pack(pic)))==pack(pic)
            viewer.stdout.close()
            assert viewer.wait(timeout=4)==1 and host.wait(timeout=4)==1
            return
        got,err=viewer.communicate(timeout=8)
        _,log=host.communicate(timeout=4)
        code=0 if valid else 1
        assert host.returncode==viewer.returncode==code,(log,err)
        return got,log
    finally:
        for p in (host,viewer):
            if p and p.poll() is None:
                p.kill()
                p.wait()

def handed_off(data,wrong_pin=False,kind=socket.SOCK_STREAM):
    # Exercise the identical mutually authenticated session over a provider FD.
    a,b=socket.socketpair(type=kind)
    procs=[]
    try:
        Path("handoff").write_bytes(data)
        for side,peer,sock,mode in (("host","view",a,"private"),("view","view" if wrong_pin else "host",b,"exact")):
            with open("handoff","rb") as src:
                fd=sock.fileno()
                script=f'exec "$@" 7<&{fd} 3<{side}.seed 4<{peer}.pub'
                procs.append(sp.Popen(["sh","-ec",script,"sh",stream,side,"fd","7",mode],
                             pass_fds=[fd],stdin=src,stdout=sp.PIPE,stderr=sp.PIPE))
        a.close()
        b.close()
        out,err=procs[1].communicate(timeout=8)
        _,log=procs[0].communicate(timeout=4)
        valid=not wrong_pin and kind==socket.SOCK_STREAM
        assert all(p.returncode==(0 if valid else 1) for p in procs),(log,err)
        assert out==(data if valid else b"")
    finally:
        a.close()
        b.close()
        for p in procs:
            if p.poll() is None:
                p.kill()
                p.wait()

def workspace():
    # A minimal 1280 x 800 workspace with a solid background.
    w,h=1280,800
    rgba=bytes([11,22,33,255])
    edge=1048576
    rect=struct.pack('<B4I4H4sIH',1,edge,edge,edge+w,edge+h,0,0,w,h,rgba,0,0)
    sky=b'\x0a'+rect[1:]
    drawing=b'RBS1'+pack(b'RBV1'+struct.pack('<HH',w,h)+sky+rect+b'\0')
    image=pack(b'RBA1'+struct.pack('<HH',w,h)+rgba*(w*h))
    return drawing,image

def live(pair):
    drawing,image=workspace()
    pcm=struct.pack('<hh',32767,-32768) if pair else struct.pack('<hh',24000,-30000)
    want=image+media(0,pcm+bytes(240*4-len(pcm)),b'')
    with socket.socket() as s:
        s.bind(('127.0.0.1',0))
        port=str(s.getsockname()[1])
    args='--mix 5<a 6<b' if pair else '--live 5<a'
    host=sp.Popen(['sh','-ec','exec "$1" desk 127.0.0.1 "$2" share 3<host.seed 4<view.pub '+args,'sh',stream,port],
                  stdin=sp.PIPE,stdout=sp.PIPE)
    client=None
    try:
        time.sleep(.2)
        with open('frames','wb') as out:
            client=sp.Popen(['sh','-ec','exec "$1" drive 127.0.0.1 "$2" draw --live 3<view.seed 4<host.pub',
                             'sh',stream,port],stdin=sp.PIPE,stdout=out)
        host.stdin.write(b'screen rbs1 %d\n'%len(drawing)+drawing+b'end\n')
        host.stdin.flush()
        until=time.monotonic()+8
        while Path('frames').stat().st_size<len(want):
            assert client.poll() is host.poll() is None and time.monotonic()<until
            time.sleep(.02)
        client.communicate(b'key 7\ndetach\n',timeout=5)
        assert client.returncode==host.wait(5)==0
        assert host.stdout.read()==b'snapshot\nkey 7\nreturn\n'
        assert Path('frames').read_bytes()==want
    finally:
        for p in (host,client):
            if p and p.poll() is None: p.kill();p.wait()

def exact(fd,size):
    data=bytearray()
    end=time.monotonic()+8
    while len(data)<size:
        assert select.select([fd],[],[],max(0,end-time.monotonic()))[0],(len(data),size)
        block=os.read(fd,size-len(data))
        assert block
        data.extend(block)
    return data

@contextmanager
def workstation(mix=False):
    with socket.socket() as s:
        s.bind(('127.0.0.1',0))
        port=str(s.getsockname()[1])
    with ExitStack() as stack:
        def pipe():
            r,w=os.pipe()
            stack.callback(os.close,r)
            stack.callback(os.close,w)
            return r,w
        commands,sink=pipe()
        feeds=[pipe(),pipe()] if mix else []
        def route():
            pipes=[os.dup(r) for r,_ in feeds]
            for fd,source in enumerate(pipes,5): os.dup2(source,fd)
        args={"preexec_fn":route,"pass_fds":(5,6)} if mix else {}
        host=sp.Popen(['sh','-ec','exec "$@" 3<host.seed 4<view.pub','sh',stream,'desk','127.0.0.1',port,
                       'private',*(['--mix'] if mix else [])],stdin=sp.PIPE,stdout=sink,**args)
        client=None
        try:
            time.sleep(.2)
            local,remote=socket.socketpair()
            stack.callback(local.close)
            stack.callback(remote.close)
            remote.setsockopt(socket.SOL_SOCKET,socket.SO_SNDBUF,2048)
            client=sp.Popen(['sh','-ec','exec "$@" 3<view.seed 4<host.pub','sh',stream,'drive','127.0.0.1',
                             port,'exact',*(['--live'] if mix else [])],stdin=sp.PIPE,stdout=remote)
            remote.close()
            assert exact(commands,9)==b'snapshot\n'
            assert not os.get_blocking(sink) and all(not os.get_blocking(r) for r,_ in feeds)
            drawing,image=workspace()
            response=b'screen rbs1 %d\n'%len(drawing)+drawing+b'end\n'
            yield host,client,commands,sink,local.fileno(),response,image,feeds
            assert os.get_blocking(sink) and all(os.get_blocking(r) for r,_ in feeds)
        finally:
            for p in (host,client):
                if p and p.poll() is None: p.kill();p.wait()

def duplex():
    with workstation() as (host,client,commands,sink,view,response,image,_):
        # Fill the command pipe while the virtual session is producing a
        # snapshot. The next key cannot be delivered until status is drained.
        queued=0
        for line in [b'key 1\n'*256,b'key 1\n']:
            try:
                while queued<2**20: queued+=os.write(sink,line)
            except BlockingIOError:
                pass
        assert 0<queued<2**20
        keys=b'key 7\n'*128
        client.stdin.write(keys);client.stdin.flush()
        time.sleep(.05)
        host.stdin.write(response);host.stdin.flush()
        # Leave the drive's frame unread to delay its ACK. A private pipe
        # must still carry the entire burst before command space is freed.
        assert select.select([view],[],[],8)[0]
        status=host.stdin.fileno()
        os.set_blocking(status,False)
        burst=b'changed\n'*16384
        end=time.monotonic()+6
        while burst:
            assert select.select([],[status],[],max(0,end-time.monotonic()))[1]
            burst=burst[os.write(status,burst):]
        os.set_blocking(status,True)
        exact(commands,queued)
        assert exact(commands,6)==keys[:6]
        assert exact(view,len(image))==image
        assert exact(commands,9)==b'snapshot\n'
        host.stdin.write(response);host.stdin.flush()
        assert exact(commands,len(keys)-6)==keys[6:]
        client.communicate(b'detach\n',timeout=5)
        assert exact(commands,7)==b'return\n'
        assert client.returncode==host.wait(5)==0

    with workstation() as (host,client,_,_,_,response,_,_):
        host.stdin.write(b'{"window":1}\n{"window":2}\n'+response);host.stdin.flush()
        assert host.wait(5)==client.wait(5)==1
    print("Duplex command backpressure, delayed ACK, 128 KiB of damage and duplicate metadata OK")

def variable_audio():
    with workstation(True) as (host,client,commands,_,view,response,image,feeds):
        host.stdin.write(response);host.stdin.flush()
        assert exact(view,len(image))==image
        at=0
        for frames in (240,480,1920,240):
            data=struct.pack('<hh',frames,-frames)*frames
            assert os.write(feeds[0][1],data)==len(data)
            expected=media(at,data,b'')
            assert exact(view,len(expected))==expected
            at+=frames
        client.stdin.write(b'detach\n');client.stdin.flush()
        assert exact(commands,7)==b'return\n'
        assert client.wait(5)==host.wait(5)==0

def paced_audio():
    with workstation(True) as (host,client,commands,_,view,response,image,feeds):
        host.stdin.write(response);host.stdin.flush()
        assert exact(view,len(image))==image
        def samples():
            for _,w in feeds: assert os.write(w,bytes(7680))==7680
        samples()
        for i in range(4):
            assert select.select([view],[],[],5)[0]
            samples()
            time.sleep(.05)  # Each ACK is later than the next 40 ms block.
            if i==1:
                client.stdin.write(b'key 9\n');client.stdin.flush()
                host.stdin.write(b'changed\n');host.stdin.flush()
            if i==3:
                client.stdin.write(b'detach\n');client.stdin.flush()
            want=media(i*1920,bytes(7680),b'')
            assert exact(view,len(want))==want
            if i==1:
                assert exact(commands,9)==b'snapshot\n'
                host.stdin.write(response);host.stdin.flush()
                assert exact(commands,6)==b'key 9\n'
        # One last interval may already be in flight when detach arrives.
        tail=media(4*1920,bytes(7680),b'')
        assert select.select([view],[],[],5)[0]
        first=os.read(view,1)
        if first: assert first+exact(view,len(tail)-1)==tail
        assert exact(commands,7)==b'return\n'
        assert client.wait(5)==host.wait(5)==0
    print("Blocking PCM descriptors, input, damage and detach at 50 ms frame latency OK")

if __name__=='__main__':
    os.umask(0o077)
    with tempfile.TemporaryDirectory() as tmp:
        os.chdir(tmp)
        for name in ('host','view'):
            sp.run(['sh','-ec','exec "$1" identity 3>"$2.seed" >"$2.pub"','sh',stream,name],check=True,timeout=5)
        # Alternating signed extrema test byte order. Never route them to playback.
        a=struct.pack('<hh',-32768,32767)*480
        b=bytes(1920)
        raw=pack(pic)
        pair=media(0,a)+media(480,b)
        if stream.name=="rbd-stream-fd":
            handed_off(raw)
            handed_off(raw,wrong_pin=True)
            handed_off(raw,kind=socket.SOCK_DGRAM)
            with socket.socket() as s:
                s.bind(("127.0.0.1",0))
                s.listen(1)
                p=sp.run(["sh","-ec",'exec "$1" view 127.0.0.1 "$2" exact 3<view.seed 4<host.pub',"sh",
                          stream,str(s.getsockname()[1])],capture_output=True,timeout=4)
                import select
                assert p.returncode==1 and not select.select([s],[],[],0)[0]
            print("Descriptor-only stream delivered authenticated frames and refused direct TCP, wrong peers and datagrams")
            sys.exit(0)
        for pcm,rc in [(a+b,0),(a+b[:-1],1),(a+b+b'x',1)]:
            Path('pcm').write_bytes(pcm)
            run=sp.run(['sh','-ec','exec "$1" mux 100 5<pcm','sh',stream],input=raw*2,capture_output=True,timeout=5)
            assert run.returncode==rc and (rc or run.stdout==pair)
        for bad in (b'',raw,media(1,b),media(0,b,b''),media(0,b[:956]),media(0,b*11),
                    media(0,b)[:-1],pair+media(959,a),pair+media(961,b),pack(b'RBM1'+bytes(8))):
            invoke(['local','--av'],bad,False)
        invoke(['local'],pair,False)
        blocked_error()
        for w,h in [(1920,1080),(3840,2160)]: hd_drawing(w,h)
        source=media(0,a)+media(480,b,b'')+media(960,a)
        assert invoke(['local','--av'],source)==source
        out,log=connection(source)
        assert out==source and b'mode=hold' in log
        assert connection(raw,False,False)[0]==raw
        # A predictable gradient followed by a constant XOR over a noisy frame.
        pixels=bytes((i*i*13+i*7)&255 for i in range(256))
        rows=(bytes(range(256)),pixels,bytes(x^42 for x in pixels))
        planes=b''.join(pack(b'RBA1'+struct.pack('<HH',64,1)+row) for row in rows)
        out,log=connection(planes,False,False,policy='planes')
        assert out==planes and log.count(b'mode=rows')>=2,log
        handed_off(raw)
        handed_off(raw,True)
        handed_off(raw,kind=socket.SOCK_DGRAM)
        assert connection(source,policy='edge')[0]==source
        connection(None,False,False)
        for server in [True,False]:
            assert connection(pair,server,not server,valid=False)[0]==b''
        print("media mux, exact, hold, edge, video-only, truncation, clock, idle disconnect and negotiation OK")
        duplex()
        variable_audio()
        paced_audio()
        os.mkfifo('a');os.mkfifo('b')
        with open('a','r+b',buffering=0) as left,open('b','r+b',buffering=0) as right:
            for pair in (False,True):
                left.write(struct.pack('<hh',24000,-30000))
                if pair: right.write(struct.pack('<hh',15000,-9000))
                live(pair)
        print("interactive input and one- and two-source audio on an idle workspace OK")
        if len(sys.argv)>2:
            presenter=stream.with_name('rbd-present')
            silence=bytes(19200)
            t=time.monotonic()
            r=sp.run([presenter,'--stats','--av'],input=b''.join(media(i*4800,silence) for i in range(6)),
                     capture_output=True,timeout=8)
            assert r.returncode==0 and b'clock_frames=28800' in r.stderr and time.monotonic()-t>=.55,r.stderr
            print(r.stderr.decode().strip())
            for bad in (raw[:-1],pack(b'RBA1'+bytes(8)),media(0,silence)):
                r=sp.run([presenter],input=bad,capture_output=True,timeout=5)
                assert r.returncode==1
            print("silent device clock, malformed input and unrequested playback refusal OK")

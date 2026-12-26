"""Exercise a separate Linux desktop, real RBD2 buffers and optional silent HDMI playback."""
import json, os, signal, socket, struct, subprocess as sp, sys, tempfile
from pathlib import Path

def launch(cmd, fd, audio=None, **opts):
    def attach():
        os.dup2(fd,3)
        os.set_inheritable(3,True)
        if audio is not None:
            os.dup2(audio,4)
            os.set_inheritable(4,True)
    return sp.Popen(cmd,pass_fds=(3,fd) if audio is None else (3,4,fd,audio),preexec_fn=attach,stdin=sp.PIPE,stdout=sp.PIPE,stderr=sp.PIPE,**opts)

def frame(i,av):
    pixel=bytes([10,20,30+i,255])
    video=b'RBA1'+struct.pack('<HH',320,180)+pixel*(320*180)
    sound=b'RBM1'+struct.pack('<II',4800*i,4800)+bytes(19200) if av else b''
    return struct.pack('<I',len(video)+len(sound))+sound+video

def backpressure(exe,stall=False):
    # Offer two sealed surfaces on a packet socket whose send queue is full.
    # Invalid input ahead of the video must leave the presenter running.
    import array, contextlib, fcntl, time
    size=640*480*4
    magic=0x32444252
    hdr=struct.Struct('<5I')
    server,client=socket.socketpair(type=socket.SOCK_SEQPACKET)
    release,event=socket.socketpair(type=socket.SOCK_SEQPACKET)
    with server,client,release,event,contextlib.ExitStack() as cleanup:
        fds=array.array('i')
        for _ in range(2):
            fd=os.memfd_create("present-test",os.MFD_ALLOW_SEALING)
            cleanup.callback(os.close,fd)
            os.ftruncate(fd,size)
            fcntl.fcntl(fd,fcntl.F_ADD_SEALS,fcntl.F_SEAL_SHRINK|fcntl.F_SEAL_GROW|fcntl.F_SEAL_SEAL)
            fds.append(fd)
        fds.append(event.fileno())
        server.settimeout(5)
        client.setsockopt(socket.SOL_SOCKET,socket.SO_SNDBUF,4096)
        buffered=0
        try:
            while buffered<256:
                client.send(b'x',socket.MSG_DONTWAIT)
                buffered+=1
        except BlockingIOError:
            pass
        assert 0<buffered<256
        server.sendmsg([hdr.pack(magic,1,28,1,size)],[(socket.SOL_SOCKET,socket.SCM_RIGHTS,fds)])
        for field in range(5):
            values=[magic,7,28,1,5]
            values[field]=0
            server.send(hdr.pack(*values)+b'close')
        view=launch([exe,'--stats','--hold'],client.fileno())
        try:
            view.stdin.write(frame(0,False))
            if not stall:
                view.stdin.close()
                view.stdin=None
            end=time.monotonic()+5
            while os.pread(fds[0],4,size-4)!=bytes([0,0,0,255]):
                assert view.poll() is None and time.monotonic()<end
                time.sleep(.01)
            time.sleep(.05)
            assert view.poll() is None
            for _ in range(buffered): assert server.recv(64)==b'x'
            assert server.recv(64)==hdr.pack(magic,2,28,1,44)
            assert server.recv(64)[12:].rstrip(bytes(1))==b'Remote view'
            assert server.recv(64)==hdr.pack(magic,3,28,2,0)
            if stall:
                # Leave both inputs idle with a committed buffer outstanding.
                assert view.wait(timeout=5)==1 and b'interrupted' in view.stderr.read()
                print("Idle presentation still enforces the release deadline")
                return
            release.send(struct.pack('<II',1,2))
            server.send(hdr.pack(magic,7,28,2,5)+b'close')
            _,stats=view.communicate(timeout=5)
            assert view.returncode==0 and stats.startswith(b'presented=1 '),stats
            print("Packet send backpressure and validated private input OK")
        finally:
            if view.poll() is None: view.kill();view.wait()

def run(root,av,isolated=False):
    with tempfile.TemporaryDirectory() as tmp:
        Path(tmp,'notes').mkdir(mode=0o700)
        a,b=socket.socketpair(socket.AF_UNIX,socket.SOCK_SEQPACKET)
        worker=None
        with a,b:
            desk=launch([root/'rbd-session','--view-headless'],a.fileno(),cwd=tmp,env=dict(os.environ,HOME=tmp,RBD_TEST_PIXELS='1'))
            if isolated:
                config=Path(tmp)/"pcm.conf"
                config.write_text("pcm.null { type null }\n")
                x,y=socket.socketpair(socket.AF_UNIX,socket.SOCK_SEQPACKET)
                with x,y:
                    worker=launch([root/"rbd-audio","null"],x.fileno(),env=dict(os.environ,ALSA_CONFIG_PATH=str(config)))
                    view=launch([root/"rbd-present-ipc","--av","--stats","--hold"],b.fileno(),y.fileno())
            else:
                view=launch([root/'rbd-present','--stats','--hold']+(['--av'] if av else []),b.fileno())
        try:
            def until(prefix):
                while True:
                    line=desk.stdout.readline()
                    if not line: raise AssertionError((desk.poll(),view.poll()))
                    if line.startswith(prefix): return line
                    if line.startswith(b'closed 28'): raise AssertionError(view.communicate(timeout=2))
            if isolated:
                # ALSA null consumes instantly. Pace delivery by display acknowledgements.
                for i in range(6):
                    view.stdin.write(frame(i,av))
                    view.stdin.flush()
                    until(b"frame 28 ")
            else:
                view.stdin.write(b''.join(frame(i,av) for i in range(6)))
            view.stdin.close()
            view.stdin=None
            if not isolated:
                for _ in range(6): until(b'frame 28 ')
            desk.stdin.write(b'game\npointer 350 350\ndown\nup\nkeyboard tree\nui tree\nscreen\n')
            desk.stdin.flush()
            assert until(b'keyboard ')==b'keyboard window 28 Remote view\n'
            node=json.loads(until(b'{"window"'))["controls"][0]
            assert node["role"]=="label" and node["name"]=="Remote view" and not node["enabled"]
            assert until(b'screen rgba ')==b'screen rgba 4096000\n'
            screen=desk.stdout.read(1280*800*4)
            raw=b''.join(screen[4*(y*1280+228):4*(y*1280+868)] for y in range(170,650))
            black=b'\0\0\0\xff'*(640*60)
            assert raw==black+bytes([10,20,35,255])*(640*360)+black
            if av:
                import time
                time.sleep(.25)
            desk.stdin.write(b'close\n')
            desk.stdin.flush()
            _,stats=view.communicate(timeout=4)
            assert view.returncode==0 and stats.startswith(b'presented=6 skipped=0 clock_frames='+ (b'28800 ' if av else b'0 ')),stats
            if worker:
                assert worker.wait(timeout=5)==0,worker.stderr.read()
            until(b'closed 28')
            _,err=desk.communicate(b'return\n',timeout=5)
            assert not desk.returncode and not err,err
            print("Remote view, letterbox pixels, local focus, close",stats.decode().strip())
        finally:
            for child in [view,desk,worker]:
                if child and child.poll() is None:
                    child.kill()
                    child.wait()

if __name__=='__main__':
    assert os.getuid()!=0
    signal.signal(signal.SIGALRM,lambda *_:sys.exit("presentation test timed out"))
    signal.alarm(30)
    for stall in (False,True): backpressure(Path(sys.argv[1]).resolve()/'rbd-present',stall)
    run(Path(sys.argv[1]).resolve(),False)
    if '--av' in sys.argv: run(Path(sys.argv[1]).resolve(),True)
    if "--audio-service" in sys.argv: run(Path(sys.argv[1]).resolve(),True,True)

"""Exercise a separate Linux desktop, real RBD2 buffers and optional silent HDMI playback."""
import json, os, signal, socket, struct, subprocess as sp, sys, tempfile
from pathlib import Path

def launch(cmd, fd, **opts):
    def attach():
        os.dup2(fd,3)
        os.set_inheritable(3,True)
    return sp.Popen(cmd,pass_fds=(3,fd),preexec_fn=attach,stdin=sp.PIPE,stdout=sp.PIPE,stderr=sp.PIPE,**opts)

def frame(i,av):
    pixel=bytes([10,20,30+i,255])
    video=b'RBA1'+struct.pack('<HH',320,180)+pixel*(320*180)
    sound=b'RBM1'+struct.pack('<II',4800*i,4800)+bytes(19200) if av else b''
    return struct.pack('<I',len(video)+len(sound))+sound+video

def run(root,av):
    with tempfile.TemporaryDirectory() as tmp:
        Path(tmp,'notes').mkdir(mode=0o700)
        a,b=socket.socketpair(socket.AF_UNIX,socket.SOCK_SEQPACKET)
        with a,b:
            desk=launch([root/'rbd-session','--view-headless'],a.fileno(),cwd=tmp,env=dict(os.environ,HOME=tmp,RBD_TEST_PIXELS='1'))
            view=launch([root/'rbd-present','--stats','--hold']+(['--av'] if av else []),b.fileno())
        try:
            view.stdin.write(b''.join(frame(i,av) for i in range(6)))
            view.stdin.close()
            view.stdin=None
            def until(prefix):
                while True:
                    line=desk.stdout.readline()
                    if not line: raise AssertionError((desk.poll(),view.poll()))
                    if line.startswith(prefix): return line
                    if line.startswith(b'closed 28'): raise AssertionError(view.communicate(timeout=2))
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
            until(b'closed 28')
            _,err=desk.communicate(b'return\n',timeout=5)
            assert not desk.returncode and not err,err
            print("Remote view, letterbox pixels, local focus, close",stats.decode().strip())
        finally:
            for child in [view,desk]:
                if child.poll() is None:
                    child.kill()
                    child.wait()

if __name__=='__main__':
    assert os.getuid()!=0
    signal.signal(signal.SIGALRM,lambda *_:sys.exit("presentation test timed out"))
    signal.alarm(30)
    run(Path(sys.argv[1]).resolve(),False)
    if '--av' in sys.argv: run(Path(sys.argv[1]).resolve(),True)

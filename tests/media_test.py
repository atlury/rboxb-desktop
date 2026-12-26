"""Exercise real rbd-stream processes. Optional local playback uses only silence."""
import os, socket, struct, subprocess as sp, sys, tempfile, time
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
        for pcm,rc in [(a+b,0),(a+b[:-1],1),(a+b+b'x',1)]:
            Path('pcm').write_bytes(pcm)
            run=sp.run(['sh','-ec','exec "$1" mux 100 5<pcm','sh',stream],input=raw*2,capture_output=True,timeout=5)
            assert run.returncode==rc and (rc or run.stdout==pair)
        for bad in (b'',raw,media(1,b),media(0,b,b''),media(0,b[:956]),media(0,b*11),
                    media(0,b)[:-1],pair+media(959,a),pair+media(961,b),pack(b'RBM1'+bytes(8))):
            invoke(['local','--av'],bad,False)
        invoke(['local'],pair,False)
        source=media(0,a)+media(480,b,b'')+media(960,a)
        assert invoke(['local','--av'],source)==source
        out,log=connection(source)
        assert out==source and b'mode=hold' in log
        assert connection(raw,False,False)[0]==raw
        assert connection(source,policy='edge')[0]==source
        connection(None,False,False)
        for server in [True,False]:
            assert connection(pair,server,not server,valid=False)[0]==b''
        print("media mux, exact, hold, edge, video-only, truncation, clock, idle disconnect and negotiation OK")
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

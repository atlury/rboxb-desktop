"""Linux session test for a fifth, externally rendered RBD2 window. No GPU needed."""
import os, socket, struct, subprocess, sys, tempfile
from pathlib import Path

binary=Path(sys.argv[1]).resolve()
assert os.getuid()!=0
wire=struct.Struct('<5I')
magic,game,size=0x32444252,28,640*480*4
with tempfile.TemporaryDirectory() as tmp:
    Path(tmp,'notes').mkdir(mode=0o700)
    owner,client=socket.socketpair(socket.AF_UNIX,socket.SOCK_SEQPACKET)
    def attach():
        os.dup2(owner.fileno(),3)
        os.set_inheritable(3,True)
    proc=subprocess.Popen([binary,'--game-headless'],cwd=tmp,pass_fds=(3,owner.fileno()),
                          preexec_fn=attach,stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=subprocess.PIPE)
    owner.close()
    client.settimeout(6)
    fds=[]
    try:
        data,fds,flags,_=socket.recv_fds(client,wire.size,3)
        assert not flags and wire.unpack(data)==(magic,1,game,1,size) and len(fds)==3
        release=socket.socket(fileno=fds.pop())
        release.settimeout(6)
        with release:
            for epoch in range(2,10):
                slot=epoch%2
                assert os.pwrite(fds[slot],bytes([epoch])*size,0)==size
                client.sendall(wire.pack(magic,3,game,epoch,slot))
                assert release.recv(16)==struct.pack('<Q',(epoch<<32)|1)
            def focus(command,mode):
                proc.stdin.write(command+b'\n')
                proc.stdin.flush()
                assert client.recv(128)==wire.pack(magic,10,game,9,8)+struct.pack("<HHi",0,mode,0)
            focus(b'game',1)
            focus(b'game',0)
            focus(b'pointer 350 350\ndown\nup',1)
            focus(b'cancel',0)
            # A replay must disconnect just this client. No release is owed.
            client.sendall(wire.pack(magic,3,game,9,1))
            assert release.recv(16)==b''
        out,err=proc.communicate(b'return\n',timeout=6)
        assert proc.returncode==0 and not err,(proc.returncode,err)
        assert out.count(b'frame 28 ')==8 and out.count(b'closed 28\n')==1
        assert b'damage 228 170 640 480\n' in out and b'closed 1\n' not in out
    finally:
        if proc.poll() is None:
            proc.kill()
            proc.wait()
        client.close()
        for fd in fds:
            os.close(fd)
print("Game capture, release, click, cancel, slot alternation, release epochs, desktop damage and isolated replay refusal OK")

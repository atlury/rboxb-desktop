"""Pipe --capture /path/rbd-session on Linux to --check /path/rbd-view on the endpoint."""
from pathlib import Path
import hashlib, json, os, re, signal, struct, subprocess, sys, tempfile

def capture(binary, mode, tmp, apps=None):
    ref=mode=="--headless"
    with subprocess.Popen([binary,mode],cwd=tmp,env=dict(os.environ,HOME=tmp,RBD_TEST_PIXELS="1"),
                          stdin=subprocess.PIPE,stdout=subprocess.PIPE) as p:
        def send(s):
            p.stdin.write(s.encode()+b"\n")
            p.stdin.flush()
        def wait(prefix):
            for _ in range(128):
                line=p.stdout.readline().decode().strip()
                assert line,(prefix,p.poll())
                if line.startswith(prefix): return line
                assert line!="refused",(prefix,line)
            raise AssertionError(prefix)
        def tree():
            send("ui tree")
            obj=json.loads(wait("{"))
            assert obj["window"]==app
            assert len({n["id"] for n in obj["controls"]})==len(obj["controls"])
            return obj["frame"],{n["name"]:n for n in obj["controls"]}
        def shot(tag,cached=""):
            send("scene"+(" "+cached if cached else ""))
            _,fmt,who,v,x,y,w,h,n=wait("scene ").split()
            assert int(who)==app and fmt==("rgba" if ref else "rbv1")
            if cached:
                assert v==cached and int(n)==0
            else:
                frame=p.stdout.read(int(n))
                assert len(frame)==int(n)>0
                if ref:
                    assert len(frame)==int(w)*int(h)*4
                    payload=hashlib.sha256(frame).digest()
                else:
                    assert len(frame)<=131072 and struct.unpack_from("<4sHH",frame)==(b"RBV1",int(w),int(h))
                    payload=frame
                out=sys.stdout.buffer
                out.write(f"{fmt} {tag} {w} {h} {len(payload)}\n".encode()+payload)
                out.flush()
            return int(x),int(y),v
        try:
            assert {int(wait("frame ").split()[1]) for _ in range(4)}=={1,2,3,4}
            if apps:
                for app,name in enumerate(apps,1):
                    send("open "+name)
                    if app>4: wait(f"frame {app} ")
                    tree()
                    shot("app"+str(app))
                    send("close")
                    wait(f"closed {app}")
                # A real photograph is not reconstructible from the display list.
                pic=Path(tmp,"notes","Capture.ppm")
                pic.write_bytes(b"P6\n320 180\n255\n"+bytes(172800))
                pic.chmod(0o600)
                send("open Viewer")
                wait("frame 19 2")
                send("scene")
                wait("refused")
                send("return")
                assert p.wait(5)==0
                return
            send("deskbar")
            send("screen")
            _,fmt,n=wait("screen ").split()
            assert fmt==("rgba" if ref else "rbs1")
            frame=p.stdout.read(int(n))
            payload=hashlib.sha256(frame).digest() if ref else frame
            sys.stdout.buffer.write(f"{fmt} desktop 1280 800 {len(payload)}\n".encode()+payload)
            sys.stdout.buffer.flush()
            send("deskbar")
            app=4
            send("open DeskCalc")
            send("keyboard tree")
            assert wait("keyboard ")=="keyboard window 4 DeskCalc"
            wait("end")
            x,y,v=shot("start")
            assert (x,y,v)==shot("",v)
            send("mouse tree")
            ticket=wait("ticket ").split()[1]
            send(f"drag {ticket} Titlebar -23 17")
            wait("moved")
            assert shot("",v)==(x-23,y+17,v)
            old=v
            for key in "0.1+0.2=":
                v,nodes=tree()
                assert nodes[key]["role"]=="button" and nodes[key]["click"]
                send(f"click {v} {key}")
                wait("frame 4 ")
            send(f"click {old} 9")
            wait("refused")
            v,nodes=tree()
            assert nodes["Expression"]["role"]=="field"
            if not ref: assert nodes["Expression"]["value"]=="0.3",nodes["Expression"]
            shot("result")
            send("resize 12 8")
            wait("frame 4 ")
            shot("resize")
            for app,name in [(2,"StyledEdit"),(3,"Terminal"),(6,"Calendar"),(23,"To-Do"),
                             (24,"Updates"),(7,"Activity"),(27,"Disk Usage")]:
                send("open "+name)
                if app>4: wait(f"frame {app} ")
                v,nodes=tree()
                if app==2:
                    if not ref:
                        send("type "+old+" text wrong-target")
                        wait("refused")
                    send("text Hello" if ref else "type "+v+" text Hello")
                    wait("frame 2 ")
                    if not ref:
                        send("type "+v+" key enter")
                        wait("refused")
                        _,fields=tree()
                        assert not any("value" in f for f in fields.values())
                if app==6:
                    assert nodes["Week"]["selected"] and not nodes["Day"]["selected"]
                if app==7:
                    for cmd in ["pause"]+["refresh"]*8:
                        send(cmd)
                        wait("frame 7 ")
                if app==24:
                    assert not any(nodes[k]["enabled"] for k in ("Check","Audit","Update","Review rollback"))
                shot(name.replace(" ","_"))
            send("return")
            assert p.wait(5)==0
        finally:
            if p.poll() is None: p.kill()

def check(viewer):
    hashes={}
    seen=set()
    defaults=set()
    for line in sys.stdin.buffer:
        fmt,tag,w,h,n=line.decode().split()
        data=sys.stdin.buffer.read(int(n))
        assert len(data)==int(n)
        if fmt=="rgba":
            hashes[tag]=data
            continue
        assert fmt in ("rbv1","rbs1")
        pixels=subprocess.check_output([viewer],input=data,timeout=5)
        assert len(pixels)==4*int(w)*int(h)
        if tag.startswith("app"):
            defaults.add(int(tag[3:]))
            continue
        match=hashlib.sha256(pixels).digest()==hashes[tag]
        print(tag,len(data),"vs",len(pixels),"exact" if match else "live data differs",flush=True)
        assert match or tag in {"Activity","Disk_Usage","Calendar"}
        seen.add(tag)
    assert len(seen)==11 and seen==hashes.keys()
    if defaults:
        assert defaults==set(range(1,28))
        print("All 27 default client views replayed")

def gate(viewer):
    def rect(op=1,edge=2):
        return struct.pack("<B4I4H4BIH",op,1048576,1048576,1048576+edge,1048576+edge,
                           0,0,2,2,11,22,33,255,0,0)
    start=b"RBV1\x02\0\x02\0"
    end=b"\0"
    valid=start+rect()+end
    shell=start+rect(10)+rect(12)+end
    desk=b"RBS1"+struct.pack("<I",len(shell))+shell+struct.pack("<I",len(valid))
    for frame in [valid,desk+valid]:
        assert subprocess.check_output([viewer],input=frame,timeout=3)==bytes([11,22,33,255])*4
    bad=[valid[:i] for i in range(len(valid))]
    bad += [valid+b"x",valid[:-1]+b"x",b"RBV2"+valid[4:],start+rect(12)+end,
            valid[:4]+b"\xff\xff"+valid[6:],start+rect(99)+end,desk,desk+valid[:-1],
            desk+desk+valid,valid[:-1]+rect(1,8192)+end,bytes(1048577)]
    # Child dimensions match, but a smaller clip cannot authorize the entire slot.
    clipped=bytearray(desk+valid)
    struct.pack_into("<H",clipped,8+8+35+21,1)
    bad.append(clipped)
    for data in bad:
        p=subprocess.run([viewer],input=data,capture_output=True,timeout=3)
        assert p.returncode==1 and not p.stdout,(p.returncode,p.stderr[:128])
    print(f"Independent window and desktop replay passed. Rejected {len(bad)} incomplete or invalid inputs without output.")

if __name__=="__main__":
    if sys.argv[1]=="--capture":
        assert os.geteuid()!=0
        signal.alarm(80)
        with tempfile.TemporaryDirectory() as tmp:
            (Path(tmp)/"notes").mkdir(mode=0o700)
            for mode in ("--headless","--virtual"):
                capture(Path(sys.argv[2]).resolve(),mode,tmp)
            if len(sys.argv)==4:
                apps=re.findall(r'^\s*X\([A-Z]+,"([^"]+)"\)',Path(sys.argv[3]).read_text(),re.M)
                assert len(apps)==27
                capture(Path(sys.argv[2]).resolve(),"--virtual",tmp,apps)
    elif sys.argv[1]=="--gate":
        gate(sys.argv[2])
    else:
        assert sys.argv[1]=="--check"
        check(sys.argv[2])

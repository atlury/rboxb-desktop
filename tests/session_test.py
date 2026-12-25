"""Run as a non-root user on the Pi. No display or USB device is opened."""
from pathlib import Path
from tempfile import TemporaryDirectory
import os, queue, select, signal, subprocess, sys, threading, time

binary = Path(sys.argv[1]).resolve()
if os.getuid() == 0:
    raise SystemExit("Run as the desktop user")

service_fds=[]
def filters(rows):
    return next((int(row.split()[1]) for row in rows if row.startswith("Seccomp_filters:")),None)
inherited=filters(Path("/proc/self/status").read_text().splitlines())

def service(pid):
    for f in Path("/proc").glob("[0-9]*/status"):
        try:
            rows=f.read_text().splitlines()
        except (FileNotFoundError,ProcessLookupError,PermissionError):
            continue
        if f"PPid:\t{pid}" in rows and "Name:\trbd-service" in rows:
            assert "NoNewPrivs:\t1" in rows and "Seccomp:\t2" in rows
            if inherited is not None: assert filters(rows)>inherited
            service_fds.append(os.pidfd_open(int(f.parent.name)))
            return
    raise AssertionError(("No filtered service",pid))

def read():
    return lines.get(timeout=6)

def expect(prefix):
    for _ in range(48):
        line = read()
        if line.startswith(prefix):
            return line
        assert not line.startswith("closed "), (line, prefix)
    raise AssertionError(prefix)

def send(cmd):
    print(cmd, file=proc.stdin, flush=True)

def tray():
    send("tray tree")
    assert expect("tray")=="tray"
    nodes={}
    for name in ("temperature","graphs","usb","notifications","awake","access"):
        tag,x,y,w,h,key,hint=read().split(None,6)
        assert tag=="button" and key==name and int(w)>=26 and int(h)>=26
        nodes[name]=(int(x),int(y),hint)
    assert read()=="end"
    return nodes

def mouse(held=0):
    send("mouse tree")
    _,x,y,owner=expect("mouse ").split()
    assert int(owner)==held and read()=="window 4 DeskCalc"
    points={}
    for key in ("Titlebar","Close","Zoom","ResizeSE"):
        tag,l,t,w,h,name=read().split()
        assert tag=="target" and name==key
        points[key]=(int(l)+int(w)//2,int(t)+int(h)//2)
    ticket=None if held else expect("ticket ").split()[1]
    assert read()=="end"
    return (int(x),int(y)),points,ticket

def tree(app, version):
    send("tree")
    assert expect("window ") == f"window {app} {version}"
    nodes = {}
    while True:
        line = read()
        if line == "end":
            return nodes
        kind, x, y, w, h, name = line.split(" ", 5)
        assert kind in ("button","label") and name not in nodes
        assert 0 <= int(x) < int(x)+int(w) <= 1280
        assert 0 <= int(y) < int(y)+int(h) <= 800
        nodes[name] = (int(x), int(y))

with TemporaryDirectory() as tmp:
    notes = Path(tmp)/"notes"
    notes.mkdir(mode=0o700)
    proc = subprocess.Popen([binary,"--headless"], cwd=tmp, stdin=subprocess.PIPE,
                            stdout=subprocess.PIPE, stderr=(errors:=open(Path(tmp)/"stderr","w+")), text=True)
    lines = queue.Queue()
    def pump():
        for row in proc.stdout:
            lines.put(row.strip())
    threading.Thread(target=pump,daemon=True).start()
    try:
        print(expect("nice "))
        children = {}
        for i in range(1,5):
            children[i] = int(expect(f"launch {i} pid ").split()[-1])
        assert len(set(children.values())) == 4
        assert {int(expect("frame ").split()[1]) for _ in range(4)} == {1,2,3,4}
        for pid in children.values():
            status = Path(f"/proc/{pid}/status").read_text().splitlines()
            assert "NoNewPrivs:\t1" in status and "Seccomp:\t2" in status
            if inherited is not None: assert filters(status)>inherited
            assert f"PPid:\t{proc.pid}" in status
        service(children[1])
        service(children[2])
        service(children[3])
        buttons=tray()
        assert buttons["notifications"][2]=="No alerts"
        send("tray")
        send("key right")
        send("key enter")
        assert tray()["graphs"][2]=="Hide live graphs"
        send("key esc")
        send("deskbar")
        send("tray tree")
        expect("tray hidden")
        send("tray usb")
        send("deskbar")
        assert tray()["graphs"][2]=="Hide live graphs"
        for name in ("graphs","awake"):
            x,y,_=buttons[name]
            send(f"pointer {x} {y}")
            send("down")
            send("up")
        assert tray()["graphs"][2]=="Show live graphs"
        assert tray()["awake"][2]=="Dim after 10 min"
        send("tray awake")
        assert tray()["awake"][2]=="Keep display awake"
        send("tray graphs")
        expect("damage 1097 41 182 165")
        send("deskbar")
        send("tray tree")
        expect("tray hidden")
        time.sleep(2.2)
        assert lines.empty(),list(lines.queue)
        send("deskbar")
        send("tray graphs")
        print("Tray names, keyboard, hit boundaries, display idle mode and folded graph suspension OK")
        assert "/etc" in tree(1,"1.2")
        send("click 1.2 /etc")
        expect("frame 1 3")
        send("click 1.2 /etc")
        expect("refused")
        send("key b")
        expect("frame 1 4")
        assert "Location" in tree(1,"1.4")
        send("go /usr/bin")
        expect("frame 1 5")
        assert "select 2" in tree(1,"1.5")
        send("click 1.5 select 2")
        expect("frame 1 6")
        send("click 1.6 Next")
        expect("frame 1 7")
        assert "select 1" not in tree(1,"1.7")
        send("text WHOAMI")
        expect("frame 1 8")
        rows=tree(1,"1.8")
        assert "select 1" in rows and "select 2" not in rows
        send("click 1.8 Clear filter")
        expect("frame 1 9")
        assert "select 2" in tree(1,"1.9")
        print("Four processes, kernel filters, named selection, paging, case-insensitive search and stale refusal OK")

        send("go /tmp")
        expect("frame 1 10")
        assert "Location (attention)" in tree(1,"1.10")
        send("go /usr")
        expect("frame 1 11")
        send("open StyledEdit")
        send("text Preserve me")
        expect("frame 2 3")
        send("close")
        expect("frame 2 4")
        assert "Note (attention)" in tree(2,"2.4")
        assert tray()["notifications"][2]=="Go to next alert"
        send("workspace 3")
        send("tray notifications")
        assert "Note (attention)" in tree(2,"2.4")
        send("click 2.4 Save")
        expect("frame 2 5")
        assert tray()["notifications"][2]=="No alerts"
        assert (notes/"Note.txt").read_bytes() == b"Preserve me"
        assert (notes/"Note.txt").stat().st_mode & 0o777 == 0o600
        send("close")
        expect("closed 2")
        send("open StyledEdit")
        new = int(expect("launch 2 pid ").split()[-1])
        assert new != children[2]
        expect("frame 2 2")
        send("click 2.2 Save")
        expect("refused")
        send("text !")
        expect("frame 2 3")
        send("save")
        expect("frame 2 4")
        assert (notes/"Note.txt").read_bytes() == b"Preserve me!"
        for epoch,key in enumerate(("key enter","text second","key home","key up","key end","text X"),5):
            send(key)
            expect(f"frame 2 {epoch}")
        send("click 5.10 Undo")
        expect("frame 2 11")
        assert "Redo" in tree(2,"5.11")
        send("click 5.11 Redo")
        expect("frame 2 12")
        send("save")
        expect("frame 2 13")
        assert (notes/"Note.txt").read_bytes()==b"Preserve me!X\nsecond"
        for epoch,key in enumerate(["key backspace","key down"]+["key backspace"]*7+["save"],14):
            send(key)
            expect(f"frame 2 {epoch}")
        assert (notes/"Note.txt").read_bytes()==b"Preserve me!"
        send("text !")
        expect("frame 2 24")
        send("undo")
        expect("frame 2 25")
        assert "Note" in tree(2,"5.25")
        print("Dirty close refusal, private save, reopen, cursor movement and undo/redo OK")

        os.kill(new,signal.SIGSTOP)
        for _ in range(100):
            if "State:\tT" in Path(f"/proc/{new}/status").read_text():
                break
            time.sleep(0.01)
        else:
            raise AssertionError("editor did not stop")
        send("open DeskCalc")
        a = tree(4,"4.2")
        # A ticket authorizes one relative action in this observation only.
        # Hold the unrelated renderer stopped through drag, cancellation and trim.
        pointer,targets,ticket=mouse()
        send(f"drag {ticket} Titlebar -54 27")
        expect("moved")
        send(f"drag {ticket} Titlebar -54 27")
        expect("refused")
        still,shifted,ticket=mouse()
        x,y=targets["Titlebar"]
        assert still==pointer and shifted["Titlebar"]==(x-54,y+27)
        send("pointer 12 30")
        send(f"drag {ticket} Titlebar 54 -27")
        expect("refused")
        _,_,ticket=mouse()
        send(f"drag {ticket} Close 10 10")
        expect("refused")
        send(f"pointer {x-54} {y+27}")
        send("down")
        send("pointer 193 200")
        assert mouse(4)[1]["Titlebar"]==(193,200)
        assert tree(4,"4.2")["7"]==(a["7"][0]+193-x,a["7"][1]+200-y)
        send("cancel")
        assert mouse()[1]==shifted
        send(f"pointer {x-54} {y+27}")
        send("down")
        send(f"pointer {x} {y}")
        send("up")
        assert mouse()[1]==targets and tree(4,"4.2")==a
        print("Live drag, named movement, replay, human takeover and cancel OK")
        keys="789()456*/123+-0.<=C"
        assert set(keys) <= a.keys()
        for i,key in enumerate(keys):
            assert a[key]==(a[keys[i%5]][0],a[keys[i//5*5]][1])
        for epoch,key in enumerate("7+5=",2):
            send(f"click 4.{epoch} {key}")
            expect(f"frame 4 {epoch+1}")
        assert expect("damage ") != "damage 0 0 1280 800"
        send("move left")
        b = tree(4,"4.6")
        assert a["7"][0] - b["7"][0] == 48
        assert "State:\tT" in Path(f"/proc/{new}/status").read_text()
        os.kill(new,signal.SIGKILL)
        expect("closed 2")
        send("open StyledEdit")
        expect("frame 2 2")
        assert "Note" in tree(2,"6.2")
        print("Stopped peer, calculator input, partial update, movement, crash, relaunch OK")

        send("open Terminal")
        for epoch,tool in enumerate(("uname","date","uptime","id","whoami"),2):
            assert tool in tree(3,f"3.{epoch}")
            send(f"click 3.{epoch} {tool}")
            expect(f"frame 3 {epoch+1}")
            assert "Command" in tree(3,f"3.{epoch+1}")
        send("key up")
        expect("frame 3 8")
        send("key enter")
        expect("frame 3 9")
        assert "Command" in tree(3,"3.9")
        send("run unknown")
        expect("frame 3 10")
        assert "Command (attention)" in tree(3,"3.10")
        send("palette")
        send("key 4")
        assert "Expression" in tree(4,"4.6")
        send("x"*97+"open Terminal")
        assert "Expression" in tree(4,"4.6")
        time.sleep(0.3)
        assert lines.empty()
        x,y=b["7"]
        send(f"pointer {x+4} {y+4}")
        send("down")
        send("up")
        expect("frame 4 7")
        for epoch,cmd in enumerate(("max","restore","snap l","restore","resize 30 16"),8):
            send(cmd)
            expect(f"frame 4 {epoch}")
            assert "Expression" in tree(4,f"4.{epoch}")
        send("open StyledEdit")
        send("palette")
        send("key C")
        send("key a")
        send("key l")
        send("key c")
        send("key enter")
        assert "Expression" in tree(4,"4.12")
        # At 1280x800 DeskCalc starts at (694,16), then moves 48 left.
        # The far corner folds the bar. Hidden thumbnails cannot take focus.
        for point in ("1279 0","1210 125"):
            send("pointer "+point)
            send("down")
            send("up")
        assert "Expression" in tree(4,"4.12")
        send("deskbar")
        send("pointer 680 29")
        send("down")
        send("pointer 1210 125")
        send("up")
        assert "Note" in tree(2,"6.2")
        send("workspace 2")
        assert "Expression" in tree(4,"4.12")
        for epoch,cmd in enumerate(("key esc","text 1/0","key enter"),13):
            send(cmd)
            expect(f"frame 4 {epoch}")
        assert "Expression (attention)" in tree(4,"4.15")
        # Hold the renderer across two requests. Only one replacement may be pending.
        os.kill(children[4],signal.SIGSTOP)
        try:
            _,_,ticket=mouse()
            send(f"drag {ticket} ResizeSE -16 -8")
            expect("moved")
            send("resize 12 8")
            send("tree")
            expect("refused")
        finally:
            os.kill(children[4],signal.SIGCONT)
        expect("frame 4 16")
        assert "Expression (attention)" in tree(4,"4.16")
        send("workspace 1")
        send("text unsaved")
        expect("frame 2 3")
        for _ in range(3):
            send("min")
            send("open StyledEdit")
            assert "Note (modified)" in tree(2,"6.3")
        send("workspace 2")
        send("pointer 1115 126")
        send("down")
        send("up")
        assert "Note (modified)" in tree(2,"6.3")
        print("Search, transfer, workspace pointer and hidden edit retention OK")
        for epoch,cmd in enumerate(("max","restore","resize 24 16"),4):
            send(cmd)
            expect(f"frame 2 {epoch}")
            assert "Note (modified)" in tree(2,f"6.{epoch}")
        send("save")
        expect("frame 2 7")
        assert (notes/"Note.txt").read_bytes()==b"Preserve me!unsaved"
        print("Pointer hit, maximize, snap, resize and dirty document continuity OK")
        note=notes/"Note.txt"
        note.write_bytes(b"external change")
        send("text "+"a"*90)
        expect("frame 2 8")
        send("text "+"b"*90)
        expect("frame 2 9")
        send("save")
        expect("frame 2 10")
        assert "Note (attention)" in tree(2,"6.10") and note.read_bytes()==b"external change"
        send("recover")
        expect("frame 2 11")
        assert (notes/"Recovered.txt").read_bytes()==b"Preserve me!unsaved"+b"a"*90+b"b"*90
        send("close")
        expect("closed 2")
        print("External save conflict and no-clobber recovery OK")
        names="Clock Calendar Activity Tasks Power Doctor Preferences Keymap FontBook Notes People Diff HexView".split()
        for i,name in enumerate(names,5):
            send({7:"tray temperature",9:"tray usb",10:"tray access"}.get(i,"open "+name))
            pid=int(expect(f"launch {i} pid ").split()[-1])
            expect(f"frame {i} 2")
            if i!=13: service(pid)
            grant=i+2
            a=tree(i,f"{grant}.2")
            assert "Content" in a,(name,a)
            if i==5:
                expect("frame 5 3")
                send("min")
                expect("damage 0 0 ")
                time.sleep(1.2)
                assert lines.empty(),list(lines.queue)
                send("open Clock")
                expect("frame 5 4")
            elif i==6:
                assert {"day 1","day 28","Previous","Next","Today"}<=a.keys()
                for epoch,cmd in enumerate(("day 28","Previous","Next","Today","Month","day 5","Day","Week","^","v"),2):
                    send(f"click {grant}.{epoch} {cmd}")
                    expect(f"frame 6 {epoch+1}")
            elif i==7:
                assert {"Overview","Memory","Processes","Pause"} <= a.keys()
                send(f"click {grant}.2 Memory")
                expect("frame 7 3")
                send(f"click {grant}.3 Pause")
                expect("frame 7 4")
                assert "Resume" in tree(7,f"{grant}.4")
                time.sleep(2.2)
                assert not any(x.startswith("frame 7 ") for x in list(lines.queue))
                send("resume")
                expect("frame 7 5")
                expect("frame 7 6")
                send("min")
                expect("damage 0 0 ")
                time.sleep(2.2)
                assert not any(x.startswith("frame 7 ") for x in list(lines.queue))
                send("open Activity")
                expect("frame 7 7")
            elif i==8:
                assert {"PID","RSS","Anon","Threads","Activity"} <= a.keys()
                for epoch,cmd in enumerate(("PID","RSS","RSS","Anon","Threads","Next","Previous"),2):
                    send(f"click {grant}.{epoch} {cmd}")
                    expect(f"frame 8 {epoch+1}")
                for epoch,cmd in enumerate(("text TRaC","key backspace","key esc","refresh"),10):
                    send(cmd)
                    expect(f"frame 8 {epoch}")
                assert "Content" in tree(8,f"{grant}.13")
            elif i in (14,15):
                send("text "+name)
                expect(f"frame {i} 3")
                send("save")
                expect(f"frame {i} 4")
                file=notes/(name+".txt")
                assert file.read_text()==name and file.stat().st_mode & 0o777==0o600
                file.write_text("external")
                send("text !")
                expect(f"frame {i} 5")
                send("save")
                expect(f"frame {i} 6")
                assert "Content (attention)" in tree(i,f"{grant}.6") and file.read_text()=="external"
                send(f"click {grant}.6 Recover")
                expect(f"frame {i} 7")
                saved=notes/("Recovered-"+name+".txt")
                assert saved.read_text()==name+"!" and saved.stat().st_mode & 0o777==0o600
            else:
                action={11:"Night",12:"Swap Y and Z"}.get(i,"Next" if "Next" in a else "Refresh")
                assert action in a
                send(f"click {grant}.2 {action}")
                expect(f"frame {i} 3")
                assert "Content" in tree(i,f"{grant}.3")
                if i in (11,12):
                    assert (notes/("Wallpaper" if i==11 else "Layout")).read_bytes()==bytes([1])
            send("close")
            expect(f"closed {i}")
            print(name,"OK")
        import tarfile
        import io
        content=b"payload"
        with tarfile.open(fileobj=(buf:=io.BytesIO()),mode="w",format=tarfile.USTAR_FORMAT) as tar:
            item=tarfile.TarInfo("document")
            item.size=len(content)
            tar.addfile(item,io.BytesIO(content))
        archive=notes/"Inbox.tar"
        archive.write_bytes(buf.getvalue()[:2048])
        archive.chmod(0o600)
        send("open Expander")
        expander=int(expect("launch 18 pid ").split()[-1])
        expect("frame 18 2")
        service(expander)
        send("expand")
        expect("frame 18 3")
        assert (notes/"Expanded.txt").read_bytes()==content
        send("expand")
        expect("frame 18 4")
        assert "Content (attention)" in tree(18,"20.4")
        for epoch,(name,kind) in enumerate((("../outside",tarfile.REGTYPE),("link",tarfile.SYMTYPE)),5):
            item=tarfile.TarInfo(name)
            item.type=kind
            archive.write_bytes(item.tobuf(format=tarfile.USTAR_FORMAT)+bytes(1024))
            send("refresh")
            expect(f"frame 18 {epoch}")
            assert "Content (attention)" in tree(18,f"20.{epoch}")
        assert (notes/"Expanded.txt").read_bytes()==content
        send("open Screenshot")
        expect("frame 20 2")
        send("capture")
        expect("frame 20 3")
        capture=(notes/"Capture.ppm").read_bytes()
        assert capture.startswith(b"P6\n320 180\n255\n") and len(capture)==172815
        assert capture[15+3*(60*320+50):][:3]==b"222"
        send("capture")
        expect("frame 20 4")
        assert "Content (attention)" in tree(20,"21.4") and (notes/"Capture.ppm").read_bytes()==capture
        send("open Viewer")
        viewer=int(expect("launch 19 pid ").split()[-1])
        expect("frame 19 2")
        service(viewer)
        assert "Content" in tree(19,"22.2")
        send("zoom")
        expect("frame 19 3")
        (notes/"Capture.ppm").write_bytes(capture[:-1])
        send("refresh")
        expect("frame 19 4")
        assert "Content (attention)" in tree(19,"22.4")
        (notes/"Capture.ppm").write_bytes(capture)
        send("refresh")
        expect("frame 19 5")
        assert "Content" in tree(19,"22.5")
        send("open AgentScreens")
        expect("frame 22 2")
        for epoch,button in enumerate(["7","+","5","=","Switch","C"],2):
            send(f"click 23.{epoch} {button}")
            expect(f"frame 22 {epoch+1}")
        assert "Content" in tree(22,"23.8")
        print("One-file extraction, redaction, exclusive capture, viewer and private controls OK")
        send("open Media")
        media=int(expect("launch 21 pid ").split()[-1])
        expect("frame 21 2")
        service(media)
        for path,body in ((notes/"Clip.wav",b"invalid"),(notes/"Clip.rgb",bytes(320*180*3))):
            path.write_bytes(body)
            path.chmod(0o600)
        send("play")
        expect("frame 21 3")
        assert "Content (attention)" in tree(21,"24.3")
        if "--pcm" in sys.argv:
            import wave
            with wave.open(str(notes/"Clip.wav"),"wb") as out:
                out.setparams((2,2,48000,0,"NONE","NONE"))
                out.writeframes(bytes(48000*4*2))
            with (notes/"Clip.rgb").open("wb") as out:
                for i in range(20):
                    out.write(bytes([i,64,240-i])*320*180)
            for path in notes.glob("Clip.*"):
                path.chmod(0o600)
            send("play")
            expect("frame 21 4")
            expect("frame 21 5")
            os.kill(media,signal.SIGSTOP)
            time.sleep(0.85)
            status=Path("/proc/asound/card1/pcm0p/sub0/status").read_text()
            assert "RUNNING" in status,status
            os.kill(media,signal.SIGCONT)
            time.sleep(1.6)
            send("tree")
            header=expect("window 21 24.")
            frames=int(header.split(".")[-1])-3
            labels=[]
            while (item:=read())!="end":
                labels.append(item)
            assert 1<frames<20 and any("Finished    Frame 20" in label for label in labels),(frames,labels)
            print("HDMI PCM kept running during renderer suspension and reached frame 20 in",frames,"commits")
        send("open Activity")
        expect("frame 7 2")
        send("pause")
        expect("frame 7 3")
        x,y=tree(7,"25.3")["Processes"]
        send(f"pointer {x+10} {y+10}")
        send("down")
        send("up")
        expect("frame 8 2")
        send("click 26.1 Activity")
        expect("refused")
        assert "RSS" in tree(8,"26.2")
        send("click 26.2 Activity")
        assert "Resume" in tree(7,"25.3")
        send("click 25.3 Processes")
        assert "RSS" in tree(8,"26.2")
        print("Activity pause, hidden suspension, Tasks search, sorting and both link paths OK")
        for grant,(i,name,action) in enumerate(((23,"To-Do","row 1"),(24,"Updates","row 2"),
                (26,"Drive Setup","Refresh"),(27,"Disk Usage","Rescan"),(25,"Logs","Live")),27):
            send("open "+name)
            pid=int(expect(f"launch {i} pid ").split()[-1])
            epoch=3 if i==25 else 2
            expect(f"frame {i} {epoch}")
            if i>=26: service(pid)
            a=tree(i,f"{grant}.{epoch}")
            assert "Content" in a and action in a,(name,a)
            if i>=26: assert "row 0" in a
            send(f"click {grant}.{epoch} {action}")
            expect(f"frame {i} {epoch+1}")
            a=tree(i,f"{grant}.{epoch+1}")
            assert "Content" in a
            if i==25: assert "Resume" in a
            if i==24:
                send("text Tracker")
                expect("frame 24 4")
                a=tree(24,f"{grant}.4")
                assert "row 1" in a and "row 0" not in a
            print(name,"OK")
        assert len(service_fds)==20,len(service_fds)
        for path in notes.iterdir():
            assert path.stat().st_mode & 0o777==0o600,path
        send("return")
        assert proc.wait(timeout=3)==0
        for fd in service_fds:
            assert select.select([fd],[],[],1)[0],"service survived desktop exit"
        errors.seek(0)
        assert not (err:=errors.read()),err
        print("PTY commands, unknown command refusal, palette, line limit and quiet output OK")
    finally:
        if proc.poll() is None:
            proc.kill()
            proc.wait()
        for fd in service_fds: os.close(fd)
        errors.close()

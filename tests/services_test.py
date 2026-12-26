"""Run explicitly as a non-root account with a private temporary home and disposable data."""
import json, os, signal, subprocess as sp, socket, tempfile, time, shutil, sys
from pathlib import Path
assert os.getuid() and len(sys.argv)>2
base=Path(sys.argv[1]).resolve()
tool=base/"rboxb"/"zpk"
os.umask(0o077)
def z(*args):
    p=sp.run([tool,*args],capture_output=True,timeout=60)
    assert p.returncode==0,(args,p.returncode,p.stderr[:120],p.stdout[:150])
    return p.stdout
def setup():
    for d in ('tree','repo','pkg','keys','authority'):Path(d).mkdir()
    for k in ('root','release'):z('keygen','-f','keys/'+k)
    shutil.copy('keys/release.pub','release.pub')
    z('trust','init','authority','keys/root.pub')
    specs=['--key','release.pub']
    idx='repo/APKINDEX.tar.gz'
    for version in (1,2):
        Path('pkg/value').write_text(str(version))
        Path('header').write_text(f'pkgname = example\npkgver = {version}-r0\narch = noarch\n')
        apk=f'repo/example-{version}-r0.apk'
        z('mkpkg','--root','pkg','-o',apk,'header')
        z('sign','--sign-key','keys/release',*specs,apk)
        if version==1:
            z(*specs,'index','-o','repo/start',apk)
            z('sign','--sign-key','keys/release',*specs,'--index','repo/start')
            z('--root','tree',*specs,'-X','repo/start','add','example')
    z(*specs,'index','-o',idx,apk)
    z('sign','--sign-key','keys/release',*specs,'--index',idx)
    z('trust','issue','keys/root','keys/root.pub','1',str(int(time.time())+600),'release.pub',idx,'ticket')
    z('trust','accept','authority','ticket')
    shutil.rmtree('keys')

def worker(role,check):
    with tempfile.TemporaryDirectory() as work:
        os.chdir(work)
        a,b=socket.socketpair(socket.AF_UNIX,socket.SOCK_SEQPACKET)
        a.settimeout(100)
        pid=os.fork()
        if not pid:
            try:
                os.dup2(b.fileno(),3)
                if role=="updates":
                    fd=os.open(tool,os.O_RDONLY)
                    os.dup2(fd,4)
                    os.set_inheritable(4,True)
                os.execve(base/"rbd-services",["rbd-services",role],dict(LC_ALL="C",PATH="/usr/bin:/bin"))
            finally:
                os._exit(126)
        b.close()
        def call(q):
            a.sendall(q.encode())
            reply=a.recv(4097).decode()
            assert 0<len(reply)<=4096,(q,reply)
            return reply
        try:
            check(call)
        finally:
            a.close()
            assert os.waitpid(pid,0)[1]==0
            os.chdir(base)

def packages(call):
    setup()
    value=Path("tree/value")
    assert call("profiles").startswith("Error")
    plan=call("review")
    assert "example 1-r0 2-r0" in plan and value.read_text()=="1",plan
    cmd="apply upgrade "+plan.split()[1]
    assert call(cmd).startswith("Activated") and value.read_text()=="2"
    assert call(cmd).startswith("Error") and call("audit")=="OK"
    assert call("review")=="Current\n"
    value.write_text("changed")
    report=call("audit")
    assert report.startswith("Audit differences") and "value" in report,report
    value.write_text("2")
    r=call("restore")
    assert "example 2-r0 1-r0" in r
    assert call("apply rollback "+r.split()[1]).startswith("Activated") and value.read_text()=="1"
    print("Signed upgrade, repeated approval refusal, audit, current and rollback passed")

def storage(call):
    assert "UUID" in call("volumes")
    assert call("format")=="Saved Volume.img"
    vol=Path("Volume.img")
    old=vol.read_bytes()
    assert len(old)==32<<20 and old[1080:1082]==b"\x53\xef"
    assert call("format").startswith("Error")
    assert call("repair")=="Saved Repaired.img"
    assert call("repair").startswith("Error") and vol.read_bytes()==old
    assert not vol.samefile("Repaired.img")
    sp.run(["/usr/sbin/e2fsck","-fn","Repaired.img"],check=True,timeout=30)
    print("Exclusive ext4 creation, repair to copy, original preservation and independent check passed")

def session(mode):
    with tempfile.TemporaryDirectory() as tmp:
        os.chdir(tmp)
        for folder in ("updates","devices","drives","notes"):
            Path(folder).mkdir(0o700)
        if mode=="--headless":
            os.chdir("updates")
            setup()
            os.chdir(tmp)
        value=Path("updates/tree/value")
        with sp.Popen([base/"rbd-session",mode],env=dict(os.environ,HOME=tmp,RBD_SERVICES="1"),
                      stdin=sp.PIPE,stdout=sp.PIPE,text=True) as child:
            def send(s):
                print(s,file=child.stdin,flush=True)
            def wait(prefix):
                for _ in range(100):
                    line=child.stdout.readline().strip()
                    assert line and line!="refused",(prefix,line,child.poll())
                    if line.startswith(prefix):return line
                raise AssertionError(prefix)
            def controls():
                send("ui tree")
                ui=json.loads(wait("{"))
                return ui["frame"],{n["name"]:n for n in ui["controls"]}
            def click(name,reply=False):
                frame,nodes=controls()
                assert name in nodes and nodes[name]["click"],(name,nodes)
                send(f"click {frame} {name}")
                wait("frame ")
                if reply:wait("frame ")
            def open_app(name,wid):
                send("open "+name)
                wait(f"frame {wid} ")
            try:
                assert {int(wait("frame ").split()[1]) for _ in range(4)}=={1,2,3,4}
                open_app("Updates",24)
                if mode=="--headless":
                    click("Check",True)
                    click("Update")
                    click("Cancel")
                    assert value.read_text()=="1"
                    click("Update")
                    extra=Path("updates/tree/extra")
                    extra.write_text("local")
                    click("Confirm",True)
                    assert extra.read_text()=="local" and value.read_text()=="1"
                    assert not controls()[1]["Update"]["enabled"]
                    extra.unlink()
                    click("Check",True)
                    click("Update")
                    click("Confirm",True)
                    assert value.read_text()=="2"
                    click("Audit",True)
                    click("Review rollback",True)
                    click("Rollback")
                    click("Confirm",True)
                    assert value.read_text()=="1"
                else:
                    assert not controls()[1]["Check"]["enabled"]
                open_app("Preferences",11)
                click("Devices")
                for name,query in [("Network","Profiles"),("Bluetooth","Discover"),("USB","List"),("Print and scan","Printers")]:
                    click(name)
                    assert controls()[1][query]["enabled"]==(mode=="--headless")
                click("Appearance")
                open_app("Drive Setup",26)
                click("Manage")
                assert controls()[1]["New ext4"]["enabled"]==(mode=="--headless")
                click("Volumes")
                open_app("Keymap",12)
                click("Disable repeat")
                assert controls()[1]["Disable repeat"]["checked"]
                send("return")
                assert child.wait(timeout=5)==0
            finally:
                if child.poll() is None:child.kill()
                os.chdir(base)
        print(mode,"controls passed")

if __name__=="__main__":
    signal.alarm(150)
    for action in sys.argv[2:]:
        if action=="desktop":
            session("--headless")
            session("--virtual")
        else:
            role,check={"storage":("drives",storage),"packages":("updates",packages)}[action]
            worker(role,check)

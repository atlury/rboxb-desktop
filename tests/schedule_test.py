"""Exercise the trusted scheduling adapter with a fresh directory and real Blood subprocesses."""
from pathlib import Path
import os, struct, subprocess as sp, sys, tempfile
sys.path.insert(0, str(Path(__file__).resolve().parents[1]/'platform'))
import schedule as worker

bins = Path(sys.argv[1]).resolve()
g = worker.Grant(1, 2, 1, 42, 3, 200, 2)
if len(sys.argv)==3:
    fd=os.open(sys.argv[2], os.O_DIRECTORY | os.O_RDONLY)
    start=worker._start
    def crash(binaries):
        try:
            worker.schedule(fd,bins,13,g,100)
            raise AssertionError('second dispatcher obtained the job')
        except BlockingIOError:
            pass
        start(binaries)
        os._exit(77)  # no cleanup or completion record
    worker._start=crash
    worker.schedule(fd,bins,13,g,100)
    raise AssertionError('expected abrupt exit')

with tempfile.TemporaryDirectory() as d:
    fd = os.open(d, os.O_DIRECTORY | os.O_RDONLY)
    def run(job, now=100, grant=g, **kw):
        return worker.schedule(fd, bins, job, grant, now, **kw)
    def arm(job):
        assert run(job, 80, create_due=100) == ('waiting',None)

    from unittest.mock import patch
    def rejected(call, exc):
        try:
            call()
        except exc:
            return
        raise AssertionError("expected failed job write")
    with patch.object(worker.sp,"check_output",side_effect=sp.TimeoutExpired("decision",3)):
        rejected(lambda:arm(30), sp.TimeoutExpired)
    record=Path(d)/"30.rbs"
    assert not record.exists()
    arm(30)
    saved=record.read_bytes()
    with patch.object(worker.os,"fsync",side_effect=OSError("temporary file sync")):
        rejected(lambda:run(30), OSError)
    assert record.read_bytes()==saved
    os.link(record,Path(d)/".30.pending")
    assert run(30,90)[0]=="waiting" and record.stat().st_nlink==1
    arm(1)
    assert run(1,99)[0]=='waiting'
    result,reply = run(1)
    assert result=='started' and b'focus=DeskCalc ' in reply
    assert run(1)==('done',None)
    try:
        arm(1)
        raise AssertionError('duplicate')
    except FileExistsError:
        pass
    for i, name in enumerate(g._fields,2):
        arm(i)
        assert run(i, grant=g._replace(**{name:100 if name=='expires' else g[i-2]+1}))[0]=='denied'
        assert run(i)[0]=='denied'
    for job, now, revoked in [(10,79,False),(11,200,False),(12,100,True)]:
        arm(job)
        assert run(job,now,revoked=revoked)[0]=='denied'
        assert run(job)[0]=='denied'

    arm(13)
    assert sp.run([sys.executable,'-B',__file__,bins,d],timeout=10).returncode==77
    os.close(fd)
    fd = os.open(d, os.O_DIRECTORY | os.O_RDONLY)
    assert run(13)==('uncertain',None)
    path = Path(d)/'13.rbs'
    path.write_bytes(path.read_bytes()[:-1])
    try:
        run(13)
        raise AssertionError('torn job')
    except ValueError:
        pass
    os.close(fd)

data = struct.pack('<19Q',*g,*g,1,90,100,80,0)
for bad in (data[:-1], data+b'x', b''):
    r=sp.run([bins/'rbd-desk','--schedule-check'],input=bad,capture_output=True,timeout=3)
    assert r.returncode==1 and not r.stdout
print('Schedule private start, replay, scope, expiry, revocation, rollback, lock, uncertain outcome and torn record OK')

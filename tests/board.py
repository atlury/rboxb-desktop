"""Check a pre-staged Linux directory via a local, unprivileged launcher. No login or installation."""
from pathlib import Path
import struct, subprocess as sp
import sys

root = Path(__file__).resolve().parents[1]

def run(*args, data=b''):
    return sp.check_output([sys.argv[1], *args], input=data, timeout=20)

def check():
    for name in ('core','auth','share','pqc','pqc-wire','mldsa'):
        result = run('rbd-'+name)
        assert result == sp.check_output([root/'bin'/('rbd-'+name)],timeout=10)
        print(name, 'matches host')
    for name, args in [
        ('classic-light', []), ('classic-dark',['classic-dark']), ('beos-light',['beos-light']),
        ('beos-dark',['beos-dark']), ('classic-light-2x',['classic-light','2x']),
        ('agent-screen-1', None), ('desk-suite', None)]:
        cmd = ['rbd-render',*args] if args is not None else [
            'olo-screen' if name=='agent-screen-1' else 'rbd-desk','--look']
        assert run(*cmd) == (root/'tests/golden'/(name+'.png')).read_bytes(), name
    assert run('rbd-desk','--live') == (root/'platform/live-desktop.png').read_bytes()
    out = run('olo-screen','--agent-repl',data=b'tree 1\nset 1 7+5=\nwindows\n')
    assert b'win screen=1 controller=agent focus=DeskCalc display=12 clicks=4' in out and b'err ' not in out
    print('7 golden PNGs, live PNG and private agent action OK')
    grant = (1,2,1,42,3,200,2)
    for now, revoked, expected in [(99,0,1),(100,0,2),(100,1,0),(200,0,0),(79,0,0)]:
        packet = struct.pack('<19Q',*grant,*grant,1,100,now,80,revoked)
        assert run('rbd-desk','--schedule-check',data=packet) == bytes([expected])
    print('schedule waiting, due, revoked, expired and clock rollback OK')
    for cmd in (('rbd-desk','--live-raw'), ('scene',)):
        frame = run(*cmd)
        assert len(frame)==640*400*4
        rows = (frame[i:i+2560] for i in range(0,len(frame),2560))
        ref = b''.join(b''.join(row[i:i+4]*2 for i in range(0,2560,4))*2 for row in rows)
        assert run('scale',data=frame) == ref
        print(cmd[0], 'Vulkan nearest 1280x800 exact')
    if sys.argv[2:]:
        print(run('clock',sys.argv[2]).decode().strip())

if __name__ == '__main__':
    if not __debug__ or len(sys.argv) not in (2,3):
        raise SystemExit("python3 tests/board.py LAUNCHER [ALSA_PCM]")
    check()

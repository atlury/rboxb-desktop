"""End-to-end verification for rbd-desk (B4 full desktop suite + live PNG)."""
from pathlib import Path
import hashlib, subprocess as sp, sys
from golden import decode_and_verify_png

ROOT = Path(__file__).resolve().parents[1]

def live_frames(desk):
    def frame(*commands):
        data = sp.check_output([desk, "--live-repl"],
            input=("\n".join((*commands, "wmstate", "raw", "quit")) + "\n").encode(), timeout=10)
        hdr, pixels = data[:-1024004], data[-1024004:-4]
        assert data.endswith(b"bye\n") and b"err\n" not in hdr and len(pixels) == 1024000
        return int(hdr.split(b"focus=")[-1]), pixels

    def text(pixels):
        return b"".join(pixels[4*(640*y+26):4*(640*y+230)] for y in range(38, 66))

    seq = b"damage\ndamage\nalttab\ndamage\nkey X\ndamage\nquit\n"
    stream = sp.check_output([desk, "--live-repl"], input=seq, timeout=10)
    assert stream == b"rgba\n" + frame()[1] + b"idle\nfocus=2\nrgba\n" + frame("alttab")[1] + b"ok\nidle\nbye\n"
    base = frame()[1]
    typed = frame("key X")[1]
    assert text(base) != text(typed)
    assert text(frame("key space", "key X")[1]) != text(typed)
    for lose, recover in [("alttab", "alttab"), ("pointer 300 70 100", "alttab"),
                          ("min", "restore"), ("close", "reopen"), ("rollup", "rollup"),
                          ("palette", "key esc")]:
        focus, after = frame(lose, "key X", recover)
        assert focus == 1 and text(after) == text(base), lose
        assert text(frame(lose, recover, "key X")[1]) == text(typed), recover
    assert frame("palette", "alttab", "pointer 300 70 100")[0] == 1
    assert frame("pointer 20 10 100")[0] == frame("pointer 210 10 100")[0] == 2
    assert base[:640*22*4] != frame("alttab")[1][:640*22*4]
    # Moving StyledEdit over Tiles changes which surface owns the same point.
    for ops, expected in [((), 1), (("alttab",), 2)]:
        focus, overlap = frame("drag 200 0", *ops, "pointer 300 70 100")
        px = 4*(640*70+300)
        reference = base if expected == 2 else frame("max")[1]
        assert focus == expected and overlap[px:px+4] == reference[px:px+4]
    print("Live frames OK (focus, modal, hidden and rolled windows, recovery, overlapping paint and hit order)")

def main():
    desk = Path(sys.argv[1]).resolve()
    live_frames(desk)
    out = sp.check_output([str(desk)], text=True, timeout=15)
    lines = out.strip().splitlines()
    assert "deskbar apps=6 focused=Terminal" in lines, lines
    assert "tracker query=.MD hits=3" in lines, lines
    assert "deskcalc expr=1/3+1/6 result=1/2" in lines, lines
    assert "terminal cell0=O fg=2" in lines, lines
    assert "preferences theme=classic-dark wcag=ok" in lines, lines
    assert any(l.startswith("activity screens=2 ewma_budget_us=") for l in lines), lines
    assert "agent-screens take_block=ok give_allow=ok" in lines, lines

    p1 = sp.run([str(desk), "--look"], capture_output=True, check=True, timeout=30)
    p2 = sp.run([str(desk), "--look"], capture_output=True, check=True, timeout=30)
    assert p1.stdout == p2.stdout, "non-deterministic rbd-desk --look PNG"
    decode_and_verify_png(p1.stdout, 640, 400)
    snap = ROOT / "tests" / "golden" / "desk-suite.png"
    assert snap.read_bytes() == p1.stdout, f"frame changed from {snap.name}"
    digest = hashlib.sha256(p1.stdout).hexdigest()[:16]
    print("rbd-desk suite OK (6 apps, Tracker .MD=3, DeskCalc 1/3+1/6=1/2, VT500 green, WCAG ok, Take Control ok)")
    print(f"PNG desk-suite         640x400 {len(p1.stdout):8}B sha256:{digest} deterministic+valid")

if __name__ == "__main__":
    main()

"""End-to-end verification for rbd-desk (B4 full desktop suite + live PNG)."""
from pathlib import Path
import hashlib, subprocess as sp, sys
from golden import decode_and_verify_png

ROOT = Path(__file__).resolve().parents[1]

def main():
    desk = Path(sys.argv[1]).resolve()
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
    snap.write_bytes(p1.stdout)
    digest = hashlib.sha256(p1.stdout).hexdigest()[:16]
    print("rbd-desk suite OK (6 apps, Tracker .MD=3, DeskCalc 1/3+1/6=1/2, VT500 green, WCAG ok, Take Control ok)")
    print(f"PNG desk-suite         640x400 {len(p1.stdout):8}B sha256:{digest} deterministic+valid")

if __name__ == "__main__":
    main()

"""End-to-end verification for olo-screen (B2 Agent Screens, named controls, Take Control, PNG)."""
from pathlib import Path
import hashlib, subprocess as sp, sys
from golden import decode_and_verify_png

ROOT = Path(__file__).resolve().parents[1]

def main():
    olo = Path(sys.argv[1]).resolve()
    out = sp.check_output([str(olo)], text=True, timeout=15)
    lines = out.strip().splitlines()
    assert lines[0] == "start screen=1 controller=agent size=640x400", lines[0]
    nodes = [l for l in lines if l.startswith("node screen=1 ")]
    assert len(nodes) == 20, f"expected 20 control nodes, got {len(nodes)}"
    assert any("role=window name=Tracker " in l and "occ=partial" in l for l in nodes), "Tracker occlusion missing"
    assert any("role=button name== at=" in l for l in nodes), "DeskCalc '=' button missing"
    clicks = [l for l in lines if l.startswith("click screen=1 ")]
    assert len(clicks) == 6, clicks
    assert "name=7 status=ok display=7 screen0_clicks=0" in clicks[0], clicks[0]
    assert "name=+ status=ok display=7 screen0_clicks=0" in clicks[1], clicks[1]
    assert "name=5 status=ok display=5 screen0_clicks=0" in clicks[2], clicks[2]
    assert "name== status=ok display=12 screen0_clicks=0" in clicks[3], clicks[3]
    assert "take screen=1 controller=human" in lines
    assert "name=9 status=denied:human-control display=12 screen0_clicks=0" in clicks[4], clicks[4]
    assert "give screen=1 controller=agent" in lines
    assert "name=C status=ok display=0 screen0_clicks=0" in clicks[5], clicks[5]
    assert lines[-1].startswith("review screen=1 result=ok ewma_budget_us="), lines[-1]

    # Live Agent Screen PNG snapshot (--look): must be deterministic and valid RGBA8 PNG.
    p1 = sp.run([str(olo), "--look"], capture_output=True, check=True, timeout=30)
    p2 = sp.run([str(olo), "--look"], capture_output=True, check=True, timeout=30)
    assert p1.stdout == p2.stdout, "non-deterministic olo-screen --look PNG"
    decode_and_verify_png(p1.stdout, 640, 400)
    snap = ROOT / "tests" / "golden" / "agent-screen-1.png"
    assert snap.read_bytes() == p1.stdout, f"frame changed from {snap.name}"
    digest = hashlib.sha256(p1.stdout).hexdigest()[:16]
    print(f"olo-screen transcript OK (20 nodes, 7+5=12, human Take Control enforced, screen0 untouched)")
    print(f"PNG agent-screen-1     640x400 {len(p1.stdout):8}B sha256:{digest} deterministic+valid")

if __name__ == "__main__":
    main()

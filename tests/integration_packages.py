"""Stage native and stream verification modules with the same pins as the shipped tools."""
import sys
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"platform"))
import session, link, present

for name,prepare in (("mac",present.prepare_mac),("session",session.package),("stream",lambda p:link.prepare(p,"rbd-stream")),
                     ("direct",lambda p:present.prepare_arm(p,"rbd-present")),
                     ("player",lambda p:present.prepare_arm(p,"rbd-present-ipc"))):
    pkg=Path(sys.argv[1])/("gate-"+name)
    pkg.mkdir()
    prepare(pkg)

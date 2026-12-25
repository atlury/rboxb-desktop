"""Pi Zero 2 W, 1080p60. Observe read-only VC4 counters or check a recorded sweep."""
from pathlib import Path
import sys, time

def observe():
    # Keep register access separate from the unprivileged KMS process.
    root=Path("/sys/kernel/debug/dri/0")
    active=False
    for line in sys.stdin:
        if line.startswith("sweep start"):
            active=True
        elif line.startswith("sweep end"):
            active=False
        if active and line.startswith("flip="):
            hd=next(int(l.split()[-1],16) for l in (root/"hdmi_regs").read_text().splitlines()
                    if "HDMI_FRAME_COUNT" in l)
            hvs={l.split()[0]:int(l.split()[-1],16) for l in (root/"hvs_regs").read_text().splitlines()
                 if "SCALER_DISPLIST1 " in l or "SCALER_DISPLACT1 " in l}
            print(line.rstrip(),f"hw={hd} latch={hvs['SCALER_DISPLACT1']} requested={hvs['SCALER_DISPLIST1']} sample={time.monotonic():.6f}")
        else:
            print(line,end="")

def check(lines):
    frames=[]
    for line in lines:
        if line.startswith("flip=") and " hw=" in line:
            frames.append(dict(field.split("=") for field in line.split()))
    if (len(frames)!=360 or lines.count("sweep start\n")!=1 or lines.count("sweep end\n")!=1 or
        "failed\n" in lines or "TXP complete: 66355200 RGB pixels, 48 HDMI flips\n" not in lines):
        raise ValueError("need a complete 1080p sweep and writeback log")
    for i,row in enumerate(frames):
        if not -0.005<float(row["sample"])-float(row["time"])<0.010:
            raise ValueError(f"late or ambiguous register sample {i}")
        if int(row["flip"])!=49+i or int(row["overlay"]) or not int(row["primary"]):
            raise ValueError(f"unexpected plane or event {i}")
        if i:
            prev=frames[i-1]
            if not .015<float(row["time"])-float(prev["time"])<.018:
                raise ValueError(f"irregular vblank timestamp {i}")
            if any((int(row[key])-int(prev[key]))%2**32!=1 for key in ("hw","sequence")):
                raise ValueError(f"counter discontinuity {i}")
            if row["latch"]!=prev["requested"] or row["latch"]==prev["latch"] or row["primary"]==prev["primary"]:
                raise ValueError(f"unconfirmed display list {i}")
    rate=359/(float(frames[-1]["time"])-float(frames[0]["time"]))
    if not 59.9<rate<60.1:
        raise ValueError("not a 60 Hz sweep")
    print(f"360 hardware samples, 359 consecutive transitions at {rate:.3f} Hz")

def capture(stream):
    # Trim at the first left-edge stripe. Full-range gray8, no scaling or interpolation.
    threshold=bytes(int(i>=216) for i in range(256))
    for i in range(360):
        left=i*(1920-32)//359
        row=bytes(left)+b"\1"*32+bytes(1920-left-32)
        image=stream.read(1920*1080)
        if len(image)!=1920*1080 or image.translate(threshold)!=row*1080:
            raise ValueError(f"unexpected stripe or incomplete frame {i}")
    if stream.read(1):
        raise ValueError("extra data after sweep")
    print("360 frames match the expected stripe on every scanline")

if __name__=="__main__":
    if sys.argv[1:]==["--observe"]:
        observe()
    elif sys.argv[1:]==["--check"]:
        check(sys.stdin.readlines())
    elif sys.argv[1:]==["--gray"]:
        capture(sys.stdin.buffer)
    else:
        raise SystemExit("use --observe, --check or --gray")

"""Check a complete RBD_FLIP_TRACE=1 direct-game desktop log from stdin."""
import statistics, sys

count=direct=overlay=0
game=[]
reported=None
for line in sys.stdin:
    if line.startswith("direct frames="):
        reported=int(line.split("=")[1])
        if direct!=reported:
            raise SystemExit("missing game flips")
    if not line.startswith("flip="):
        continue
    row=dict(field.split("=") for field in line.split())
    seq,stamp=int(row["sequence"]),float(row["time"])
    fb,n=int(row["overlay"]),int(row["direct"])
    if int(row["flip"])!=count+1 or not int(row["primary"]):
        raise SystemExit("missing callback or primary framebuffer")
    if count and (not 0<(seq-prev)%2**32<2**31 or not stamp>last):
        raise SystemExit("unordered vblank")
    if fb and fb!=overlay:
        game.append((seq,stamp))
        direct+=1
    if n!=direct:
        raise SystemExit("inconsistent overlay transition")
    count+=1
    prev,last,overlay=seq,stamp,fb

if overlay or direct<123 or direct!=reported:
    raise SystemExit("need a full trial with a confirmed overlay disable")
print(f"{count} flips, {direct} game frames")
for skip in (0,120):
    sample=game[skip:]
    ms=sorted((b-a)*1000 for (_,a),(_,b) in zip(sample,sample[1:]))
    single=sum((b-a)%2**32==1 for (a,_),(b,_) in zip(sample,sample[1:]))
    rate=len(ms)/(sample[-1][1]-sample[0][1])
    print(f"skip {skip}, {rate:.2f} Hz, {single}/{len(ms)} single-refresh intervals, "
          f"median {statistics.median(ms):.3f} ms, p95 {ms[int(.95*len(ms))]:.3f} ms")

"""Property & adversarial fuzzer for LiveDesktop WM, --live-repl, and RBP2 v2 wire peer."""
import os, random, re, socket, struct, subprocess as sp, sys

WORK = (0, 22, 480, 396)
STATE_RE = re.compile(r"^state=(\d+) rect=(-?\d+),(-?\d+),(\d+),(\d+) rolled=([01]) focus=(\d+)$")
OLO_RE = re.compile(r"^win=1 vis=([01]) rect=(-?\d+),(-?\d+),(\d+),(\d+)$")

def parse_state(line):
    m = STATE_RE.match(line)
    assert m, f"bad wmstate: {line!r}"
    return tuple(int(x) for x in m.groups())

def parse_olo(line):
    m = OLO_RE.match(line)
    assert m, f"bad olobounds: {line!r}"
    return tuple(int(x) for x in m.groups())

def check_invariants(send, max_w=480, max_h=396, step=""):
    st, x, y, w, h, rolled, focus = parse_state(send("wmstate"))
    assert 0 <= st <= 5, f"{step}: bad state {st}"
    assert focus in (1, 2), f"{step}: bad focus {focus}"
    if st in (2, 5): assert focus == 2, f"{step}: hidden editor owns focus"
    assert w >= 80 and h >= 48, f"{step}: undersize {w}x{h}"
    assert x >= 0 and y >= 22, f"{step}: neg origin ({x},{y})"
    exp_h = 22 if rolled else h
    assert x + w <= max_w and y + exp_h <= max_h, f"{step}: overflow ({x},{y},{w},{h}) rolled={rolled} > ({max_w},{max_h})"
    vis, ox, oy, ow, oh = parse_olo(send("olobounds"))
    assert vis == (0 if st in (2, 5) else 1), f"{step}: vis mismatch st={st} vis={vis}"
    assert (ox, oy, ow, oh) == (x, y, w, exp_h), f"{step}: olo mismatch {(ox,oy,ow,oh)} != {(x,y,w,exp_h)}"
    return st, x, y, w, h, rolled, focus

def fuzz_repl(desk_bin):
    p = sp.Popen([desk_bin, "--live-repl"], stdin=sp.PIPE, stdout=sp.PIPE, stderr=sp.PIPE)
    def send(cmd):
        p.stdin.write((cmd + "\n").encode("latin1"))
        p.stdin.flush()
        line = p.stdout.readline()
        assert line, f"EOF on {cmd!r}"
        return line.decode("latin1").strip()

    try:
        before = send("wmstate")
        for bad in ("drag 12x 3", "resize e - 0", "pointer a 2 3", "reclamp 2 3x"):
            assert send(bad) == "err" and send("wmstate") == before
        # 1. Deterministic pointer button routing (close/reopen, zoom, min/restore, titlebar dblclick, alttab).
        assert send("pointer 20 10 100") == "zone=3 focus=2" # HIT_CLOSE on wm_edit (x=16,y=24 -> ty1=2)
        st, *_ = check_invariants(send, step="ptr-close")
        assert st == 5
        assert send("alttab") == "focus=2" # skips closed wm_edit!
        assert send("pointer 500 380 200") == "zone=2 focus=1" # Deskbar pill reopens!
        st, *_ = check_invariants(send, step="ptr-reopen")
        assert st == 0
        assert send("pointer 230 10 300") == "zone=4 focus=1" # HIT_ZOOM maximizes!
        assert parse_state(send("wmstate"))[0] == 1
        assert send("pointer 100 10 400") == "zone=2 focus=1" # single titlebar click
        assert send("pointer 100 10 600") == "zone=2 focus=1" # 2nd click (200ms <= 400ms) un-maximizes!
        assert parse_state(send("wmstate"))[0] == 0
        assert send("pointer 210 10 900") == "zone=5 focus=2" # HIT_MINIMIZE hands focus to the remaining window
        assert parse_state(send("wmstate"))[0] == 2
        assert send("pointer 500 380 950") == "zone=2 focus=1" # Deskbar pill restores!
        assert parse_state(send("wmstate"))[0] == 0

        # 2. Adversarial inputs (100-digit overflow, i32::MIN, oversized 5000B line, garbage, NUL).
        for bad in (
            "resize w 999999999999999999999999999999999999999999999999 -999999999999999999999999999999999",
            "resize nw -2147483648 -2147483648",
            "drag 999999999999999999999999 -999999999999999999999999",
            "dblclick -999999999999999999999999",
            "dblclick 999999999999999999999999",
            "snap bogus",
            "pointer -50000 999999 0",
            "reclamp -100 -100",
            "",
            "unknown_cmd arg1 arg2",
            "x" * 5000,
        ):
            if bad == "":
                p.stdin.write(b"\n"); p.stdin.flush() # empty line is a no-op (no reply)
                check_invariants(send, step="empty-line")
                continue
            r = send(bad)
            assert r in ("ok", "err", "click", "max_toggle") or r.startswith("zone="), f"bad reply {r!r} for {bad[:30]!r}"
            if bad.startswith("reclamp"):
                check_invariants(send, max_w=80, max_h=70, step="reclamp-tiny")
                assert send("reclamp 480 396") == "ok"
            else:
                check_invariants(send, step=f"adv:{bad[:18]}")
        # Restore standard work area after huge/tiny reclamp fuzz.
        assert send("reclamp 480 396") == "ok"
        assert send("restore") == "ok"

        # 3. 400 randomized property-fuzz steps asserting strict invariants & anchor preservation!
        rng = random.Random(20261224)
        edges = ("n", "s", "e", "w", "nw", "ne", "sw", "se")
        snaps = ("l", "r", "top", "none")
        now = 1000
        for step in range(400):
            op = rng.choice(["resize", "resize", "drag", "max", "min", "restore", "snap", "rollup", "close", "reopen", "dblclick", "pointer", "alttab"])
            if op == "resize":
                pre = check_invariants(send, step=f"pre-{step}")
                edge = rng.choice(edges)
                dx = rng.randint(-600, 600)
                dy = rng.randint(-600, 600)
                assert send(f"resize {edge} {dx} {dy}") == "ok"
                post = check_invariants(send, step=f"post-{step}-{edge}")
                if pre[0] not in (2, 5):
                    # Opposite-edge anchor preservation!
                    if "w" in edge:
                        assert post[1] + post[3] == pre[1] + pre[3], f"W anchor broken {pre} -> {post}"
                    if "e" in edge:
                        assert post[1] == pre[1], f"E anchor broken {pre} -> {post}"
                    if not pre[5] and "n" in edge:
                        assert post[2] + post[4] == pre[2] + pre[4], f"N anchor broken {pre} -> {post}"
                    if not pre[5] and "s" in edge:
                        assert post[2] == pre[2], f"S anchor broken {pre} -> {post}"
            elif op == "drag":
                assert send(f"drag {rng.randint(-700, 700)} {rng.randint(-700, 700)}") == "ok"
                check_invariants(send, step=f"drag-{step}")
            elif op == "max":
                assert send("max") == "ok"
                check_invariants(send, step=f"max-{step}")
            elif op == "min":
                assert send("min") == "ok"
                check_invariants(send, step=f"min-{step}")
            elif op == "restore":
                assert send("restore") == "ok"
                check_invariants(send, step=f"restore-{step}")
            elif op == "snap":
                assert send(f"snap {rng.choice(snaps)}") == "ok"
                check_invariants(send, step=f"snap-{step}")
            elif op == "rollup":
                assert send("rollup") == "ok"
                check_invariants(send, step=f"rollup-{step}")
            elif op == "close":
                assert send("close") == "ok"
                check_invariants(send, step=f"close-{step}")
            elif op == "reopen":
                assert send("reopen") == "ok"
                check_invariants(send, step=f"reopen-{step}")
            elif op == "dblclick":
                now += rng.choice([-200, 50, 200, 400, 600])
                if now < 0: now = 0
                assert send(f"dblclick {now}") in ("click", "max_toggle")
                check_invariants(send, step=f"dbl-{step}")
            elif op == "pointer":
                now += rng.choice([50, 200, 500])
                send(f"pointer {rng.randint(-20, 660)} {rng.randint(-20, 420)} {now}")
                check_invariants(send, step=f"ptr-{step}")
            else:
                send("alttab")
                check_invariants(send, step=f"alt-{step}")

        assert send("quit") == "bye"
        rc = p.wait(timeout=10)
        assert rc == 0, f"REPL exited {rc}"
    finally:
        if p.poll() is None:
            p.kill()

def fuzz_wire_peer(wire_peer):
    cases = [
        ("truncated_len", b"\x04\x00"),
        ("huge_len", struct.pack("<I", 0xFFFFFFFF)),
        ("bad_ct_len", struct.pack("<I", 32) + b"\xaa" * 32),
        ("garbage_1088", struct.pack("<I", 1088) + bytes((i * 37) & 255 for i in range(1088))),
    ]
    for label, payload in cases:
        s1, s2 = socket.socketpair(socket.AF_UNIX, socket.SOCK_STREAM)
        proc = sp.Popen([wire_peer, "server"], stdin=s1, stdout=s1, stderr=sp.PIPE)
        s1.close()
        try:
            # Read 4B length + 1184B ek first, then inject malformed ct frame.
            got = bytearray()
            while len(got) < 1188:
                c = s2.recv(1188 - len(got))
                if not c: break
                got.extend(c)
            s2.sendall(payload)
            s2.shutdown(socket.SHUT_WR)
        except OSError:
            pass
        finally:
            s2.close()
        _, err = proc.communicate(timeout=10)
        assert proc.returncode >= 0, f"wire peer crashed (signal {-proc.returncode}) on {label}"
        assert proc.returncode != 0, f"wire peer accepted malformed {label}!"

def main():
    desk_bin = sys.argv[1]
    fuzz_repl(desk_bin)
    wire_msg = ""
    if len(sys.argv) >= 3:
        fuzz_wire_peer(sys.argv[2])
        wire_msg = " rbp2_wire_fuzz=4/4"
    print(f"WM + REPL FUZZ OK: ptr_routing=ok adv=11/11 prop_steps=400/400 anchor_inv=ok olo_sync=ok{wire_msg}")

if __name__ == "__main__":
    main()

"""Real PTY Terminal adapter running rboxb coreutils through rboxb-desktop's VT500 parser."""
from pathlib import Path
import errno, os, pty, select, signal, subprocess as sp, sys, time

RBOXB_BIN = Path(__file__).resolve().parents[2] / "rboxb" / "bin"
ALLOWED = {"date", "uname", "echo", "cal", "base64", "printf", "seq", "wc"}

def run_in_pty(cmd: list[str], timeout: float = 5.0) -> tuple[int, bytes]:
    master_fd, slave_fd = pty.openpty()
    proc = None
    try:
        try:
            proc = sp.Popen(cmd, stdin=slave_fd, stdout=slave_fd, stderr=slave_fd,
                            close_fds=True, start_new_session=True)
        finally:
            os.close(slave_fd)
        out = bytearray()
        deadline = time.monotonic() + timeout
        while True:
            left = deadline - time.monotonic()
            if left <= 0:
                raise sp.TimeoutExpired(cmd, timeout)
            if not select.select([master_fd], [], [], left)[0]:
                raise sp.TimeoutExpired(cmd, timeout)
            try:
                chunk = os.read(master_fd, 4096)
            except OSError as exc:
                if exc.errno != errno.EIO:
                    raise
                break
            if not chunk:
                break
            if len(out)+len(chunk)>65536:
                raise ValueError("PTY output too long")
            out.extend(chunk)
        return proc.wait(timeout=max(0.05,deadline-time.monotonic())), bytes(out)
    finally:
        os.close(master_fd)
        if proc is not None and proc.returncode is None:
            try:
                os.killpg(proc.pid, signal.SIGKILL)
            except ProcessLookupError:
                pass
            proc.wait()

def main():
    oracle = sys.argv[1] if len(sys.argv) > 1 else None
    cmd_name = sys.argv[2] if len(sys.argv) > 2 else "cal"
    extra = sys.argv[3:] if len(sys.argv) > 3 else []
    if cmd_name not in ALLOWED:
        raise SystemExit(f"refusing unlisted command: {cmd_name}")
    target = RBOXB_BIN / cmd_name
    if not target.exists():
        raise SystemExit(f"rboxb binary not found: {target}")
    rc, raw = run_in_pty([str(target), *extra])
    assert rc == 0 and len(raw) > 0, f"PTY {cmd_name} failed rc={rc} bytes={len(raw)}"
    if oracle:
        vt = sp.check_output([oracle, "vt500", raw.hex()], text=True, timeout=10).strip()
        st, cx, cy, fg, bg = map(int, vt.split(","))
        assert 0 <= st <= 13 and 0 <= cx < 16 and 0 <= cy < 4
        print(f"PTY+VT500 OK: cmd=rboxb/{cmd_name} rc={rc} bytes={len(raw)} vt=({st},{cx},{cy},fg={fg},bg={bg})")
    else:
        sys.stdout.buffer.write(raw)

if __name__ == "__main__":
    main()

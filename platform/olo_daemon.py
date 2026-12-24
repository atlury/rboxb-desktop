"""Persistent Unix-socket daemon hosting a single live pure-Blood `olo-screen --repl` process."""
from pathlib import Path
import os, socket, subprocess as sp, sys, tempfile

ROOT = Path(__file__).resolve().parents[1]
DEFAULT_SOCK = Path(tempfile.gettempdir()) / "rbd-olo-screen.sock"

def read_response(proc_out, is_look: bool) -> bytes:
    if is_look:
        hdr = proc_out.readline()
        assert hdr.startswith(b"PNG "), f"bad PNG header: {hdr!r}"
        n = int(hdr.split()[1])
        data = bytearray()
        while len(data) < n:
            chunk = proc_out.read(n - len(data))
            if not chunk:
                raise EOFError("olo-screen closed during PNG look")
            data.extend(chunk)
        return bytes(data)
    out = bytearray()
    while True:
        line = proc_out.readline()
        if not line:
            break
        if line == b"END\n":
            break
        out.extend(line)
        if line == b"bye\n":
            break
    return bytes(out)

def serve(bin_path: str, sock_path: Path):
    if sock_path.exists():
        sock_path.unlink()
    proc = sp.Popen([bin_path, "--repl"], stdin=sp.PIPE, stdout=sp.PIPE, bufsize=0)
    srv = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    srv.bind(str(sock_path))
    os.chmod(sock_path, 0o600)
    srv.listen(4)
    print(f"olo-daemon listening on {sock_path} (pid={proc.pid})", flush=True)
    try:
        while True:
            conn, _ = srv.accept()
            with conn:
                cmd = bytearray()
                while not cmd.endswith(b"\n"):
                    b = conn.recv(1024)
                    if not b:
                        break
                    cmd.extend(b)
                if not cmd:
                    continue
                is_look = cmd.lstrip().startswith(b"look ")
                proc.stdin.write(bytes(cmd))
                proc.stdin.flush()
                resp = read_response(proc.stdout, is_look)
                conn.sendall(resp)
                if cmd.strip() == b"quit":
                    break
    finally:
        srv.close()
        if sock_path.exists():
            sock_path.unlink()
        proc.wait(timeout=5)

def send(sock_path: Path, cmd: str) -> bytes:
    with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as c:
        c.connect(str(sock_path))
        c.sendall((cmd.strip() + "\n").encode())
        buf = bytearray()
        while True:
            chunk = c.recv(65536)
            if not chunk:
                break
            buf.extend(chunk)
        return bytes(buf)

def main():
    if len(sys.argv) < 2:
        raise SystemExit("usage: olo_daemon.py serve <olo-screen> [sock] | send [sock] <cmd...>")
    mode = sys.argv[1]
    if mode == "serve":
        bin_path = sys.argv[2]
        sock = Path(sys.argv[3]) if len(sys.argv) >= 4 else DEFAULT_SOCK
        serve(bin_path, sock)
    elif mode == "send":
        sock = Path(sys.argv[2])
        cmd = " ".join(sys.argv[3:])
        sys.stdout.buffer.write(send(sock, cmd))
    else:
        raise SystemExit(f"unknown mode: {mode}")

if __name__ == "__main__":
    main()

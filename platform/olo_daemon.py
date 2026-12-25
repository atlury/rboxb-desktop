"""Optional local adapter for one private Blood agent screen. Each connection sends one line."""
from pathlib import Path
import asyncio, os, signal, socket, stat, sys

runtime = Path(os.getenv("XDG_RUNTIME_DIR") or ".")
DEFAULT_SOCK = (runtime if runtime.is_absolute() else Path.home() / ".cache") / "rbd" / "agent.sock"
MAX_REPLY = 2 << 20

async def exchange(proc, line):
    proc.stdin.write(line + b"\n")
    await proc.stdin.drain()
    out = bytearray()
    while True:
        row = await proc.stdout.readline()
        if not row:
            raise EOFError()
        if row == b"END\n":
            return out
        if not out and row.startswith(b"PNG "):
            digits = row[4:-1]
            if not row.endswith(b"\n") or not digits.isdigit() or len(digits)>len(str(MAX_REPLY)):
                break
            size = int(digits)
            if 0 < size <= MAX_REPLY:
                return await proc.stdout.readexactly(size)
            break
        if len(row) > MAX_REPLY - len(out):
            break
        out.extend(row)
    raise ValueError("invalid response")

async def serve(binary, path):
    stop = asyncio.Event()
    active = 0
    busy = False

    async def request(reader, writer):
        nonlocal busy, active
        if active >= 8:
            writer.close()
            return
        active += 1
        try:
            line = (await asyncio.wait_for(reader.readuntil(), 2))[:-1].strip()
            if not line or len(line) > 256 or not line.isascii() or not line.decode().isprintable():
                return
            if busy or stop.is_set():
                writer.write(b"err busy\n")
            else:
                busy = True
                try:
                    writer.write(await asyncio.wait_for(exchange(proc, line), 5))
                except (ValueError, EOFError, ConnectionError, asyncio.TimeoutError):
                    stop.set()  # Discard the stream after an uncertain result. Never retry.
                    return
                finally:
                    busy = False
            await asyncio.wait_for(writer.drain(), 2)
        except (EOFError, ConnectionError, asyncio.LimitOverrunError, asyncio.TimeoutError):
            pass
        finally:
            active -= 1
            writer.close()

    if not path.is_absolute():
        raise SystemExit("Choose an absolute socket path")
    path.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
    st = path.parent.lstat()
    if not stat.S_ISDIR(st.st_mode) or st.st_uid != os.getuid() or st.st_mode & 0o077:
        raise SystemExit("Choose a private socket directory owned by this user")
    loop = asyncio.get_running_loop()
    for sig in (signal.SIGTERM, signal.SIGINT):
        loop.add_signal_handler(sig, stop.set)
    with socket.socket(socket.AF_UNIX) as sock:
        mask = os.umask(0o177)
        try:
            sock.bind(str(path))
        finally:
            os.umask(mask)
        inode = path.lstat().st_ino
        try:
            path.chmod(0o600)
            proc = await asyncio.create_subprocess_exec(binary, "--agent-repl", stdin=asyncio.subprocess.PIPE, stdout=asyncio.subprocess.PIPE)
            try:
                async with await asyncio.start_unix_server(request, sock=sock, limit=257) as server:
                    print(f"agent screen listening on {path}", flush=True)
                    tasks = [asyncio.create_task(stop.wait()), asyncio.create_task(proc.wait())]
                    try:
                        await asyncio.wait(tasks, return_when=asyncio.FIRST_COMPLETED)
                    finally:
                        for task in tasks:
                            task.cancel()
                        await asyncio.gather(*tasks, return_exceptions=True)
            finally:
                if proc.returncode is None:
                    proc.kill()
                await proc.wait()
        finally:
            if path.exists() and path.lstat().st_ino == inode:
                path.unlink()

if __name__ == "__main__":
    if len(sys.argv) in (3, 4) and sys.argv[1] == "serve":
        asyncio.run(serve(sys.argv[2], Path(sys.argv[3]) if len(sys.argv) == 4 else DEFAULT_SOCK))
    elif len(sys.argv) >= 4 and sys.argv[1] == "send":
        line = " ".join(sys.argv[3:])
        if not line.strip() or len(line)>256 or not line.isascii() or not line.isprintable():
            raise SystemExit("expected one printable command of at most 256 bytes")
        with socket.socket(socket.AF_UNIX) as client:
            client.settimeout(8)
            client.connect(sys.argv[2])
            client.sendall(line.encode() + b"\n")
            with client.makefile("rb") as stream:
                sys.stdout.buffer.write(stream.read(MAX_REPLY + 1))
    else:
        raise SystemExit("usage: olo_daemon.py serve <olo-screen> [socket] | send <socket> <command...>")

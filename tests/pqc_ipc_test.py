"""Spawn two separate OS processes (server & client) over a real kernel AF_UNIX socket."""
import socket, subprocess as sp, sys

peer = sys.argv[1]
s_srv, s_cli = socket.socketpair(socket.AF_UNIX, socket.SOCK_STREAM)
try:
    p_srv = sp.Popen([peer, "server"], stdin=s_srv, stdout=s_srv, stderr=sp.PIPE, text=True)
    p_cli = sp.Popen([peer, "client"], stdin=s_cli, stdout=s_cli, stderr=sp.PIPE, text=True)
    # Close parent copies so EOF propagates cleanly if either peer exits early.
    s_srv.close()
    s_cli.close()
    _, err_srv = p_srv.communicate(timeout=30)
    _, err_cli = p_cli.communicate(timeout=30)
    if p_srv.returncode != 0 or p_cli.returncode != 0:
        raise SystemExit(
            f"IPC FAIL srv={p_srv.returncode} ({err_srv.strip()}) cli={p_cli.returncode} ({err_cli.strip()})"
        )
    assert "mlkem768=ok" in err_srv and "rbp2_v2=ok" in err_srv and "replay_rejected=ok" in err_srv and "tamper_rejected=ok" in err_srv
    assert "roundtrip=4/4" in err_cli and "rbp2_v2=ok" in err_cli
    print(f"AF_UNIX 2-PROC IPC OK: {err_srv.strip()} | {err_cli.strip()}")
finally:
    for s in (s_srv, s_cli):
        try:
            s.close()
        except OSError:
            pass

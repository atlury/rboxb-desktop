"""Launch 3 separate real OS processes (daemon, desk-client, olo-agent) over AF_UNIX + sealed memfd."""
import os, socket, subprocess as sp, sys

peer = sys.argv[1]
s_dc, s_cli = socket.socketpair(socket.AF_UNIX, socket.SOCK_STREAM)
s_da, s_agt = socket.socketpair(socket.AF_UNIX, socket.SOCK_STREAM)
mfd = os.memfd_create("rbd-mp-win10", os.MFD_ALLOW_SEALING | os.MFD_CLOEXEC)

try:
    p_dmn = sp.Popen(
        [peer, "daemon", str(s_dc.fileno()), str(s_da.fileno()), str(mfd)],
        stderr=sp.PIPE,
        text=True,
        pass_fds=(s_dc.fileno(), s_da.fileno(), mfd),
    )
    p_cli = sp.Popen(
        [peer, "client", str(s_cli.fileno()), str(mfd)],
        stderr=sp.PIPE,
        text=True,
        pass_fds=(s_cli.fileno(), mfd),
    )
    p_agt = sp.Popen(
        [peer, "agent", str(s_agt.fileno())],
        stderr=sp.PIPE,
        text=True,
        pass_fds=(s_agt.fileno(),),
    )
    s_dc.close(); s_cli.close(); s_da.close(); s_agt.close(); os.close(mfd)
    mfd = -1
    _, e_dmn = p_dmn.communicate(timeout=30)
    _, e_cli = p_cli.communicate(timeout=30)
    _, e_agt = p_agt.communicate(timeout=30)
    if p_dmn.returncode != 0 or p_cli.returncode != 0 or p_agt.returncode != 0:
        raise SystemExit(
            f"MP FAIL dmn={p_dmn.returncode}({e_dmn.strip()}) "
            f"cli={p_cli.returncode}({e_cli.strip()}) agt={p_agt.returncode}({e_agt.strip()})"
        )
    assert "peercred=ok" in e_dmn and "fb_crc=ok" in e_dmn and "reorder_diff=ok" in e_dmn and "taint_json=ok" in e_dmn and "half_open=ok" in e_dmn and "frame_epoch=2" in e_dmn
    assert "fb=32x16" in e_cli and "sealed=ok" in e_cli and "clicked=Save" in e_cli
    assert "checks=6/6" in e_agt and "taint_json=ok" in e_agt and "rbp2_v2=ok" in e_agt
    print(f"MP 3-PROC DESKTOP OK: {e_dmn.strip()} | {e_cli.strip()} | {e_agt.strip()}")
finally:
    for s in (s_dc, s_cli, s_da, s_agt):
        try:
            s.close()
        except OSError:
            pass
    if mfd >= 0:
        try:
            os.close(mfd)
        except OSError:
            pass

"""One private DeskCalc start per durable job. Called only by a trusted local authority."""
import fcntl, os, stat, struct, subprocess as sp, zlib
from typing import NamedTuple

class Grant(NamedTuple):
    subject: int
    device: int
    screen: int
    grant_id: int
    revision: int
    expires: int
    apps: int

DENIED, WAITING, CLAIMED, DONE = range(4)
RECORD = struct.Struct('<4s7QHQQB')  # grant, job, due, last observation, state

def _save(directory, grant, job, due, now, state, create=False):
    body = RECORD.pack(b'RBS1', *grant, job, due, now, state)
    data = body + struct.pack('<I', zlib.crc32(body))
    name, temp = f'{job}.rbs', f'.{job}.pending'
    fd = os.open(temp, os.O_WRONLY | os.O_CREAT | os.O_EXCL | os.O_NOFOLLOW, 0o600, dir_fd=directory)
    try:
        with os.fdopen(fd, 'wb', buffering=0) as out:
            if out.write(data) != len(data):
                raise OSError('short schedule write')
            os.fsync(out.fileno())
        if create:
            os.link(temp, name, src_dir_fd=directory, dst_dir_fd=directory)
        else:
            os.replace(temp, name, src_dir_fd=directory, dst_dir_fd=directory)
            temp = None
    finally:
        if temp is not None:
            os.unlink(temp, dir_fd=directory)
    os.fsync(directory)

def _read(fd, job):
    data = os.pread(fd, RECORD.size+5, 0)
    if (len(data) != RECORD.size+4 or data[:4] != b'RBS1' or
            zlib.crc32(data[:-4]) != int.from_bytes(data[-4:], 'little')):
        raise ValueError('invalid schedule record')
    _, *grant, saved, due, seen, state = RECORD.unpack(data[:-4])
    if saved != job or state > DONE:
        raise ValueError('invalid job or state')
    return Grant(*grant), due, seen, state

def _start(binaries):
    reply = sp.check_output([binaries/'olo-screen', '--agent-repl'], input=b'windows\n', timeout=5)
    if b'win screen=1 controller=agent focus=DeskCalc ' not in reply:
        raise RuntimeError('private DeskCalc screen not confirmed')
    return reply

def schedule(directory, binaries, job, current, now, *, create_due=None, revoked=False):
    """The caller owns the directory FD, policy and clock. Retain terminal records to suppress retries."""
    root = os.fstat(directory)
    if not stat.S_ISDIR(root.st_mode) or root.st_uid != os.getuid() or root.st_mode & 0o077:
        raise PermissionError('private directory required')
    if type(job) is not int or not 1 <= job <= 65535:
        raise ValueError('invalid job')
    flags = os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK
    def checked(name, extra=0):
        fd = os.open(name, flags | extra, 0o600, dir_fd=directory)
        try:
            st = os.fstat(fd)
            if not stat.S_ISREG(st.st_mode) or st.st_nlink != 1 or st.st_uid != root.st_uid or st.st_mode & 0o077:
                raise PermissionError('private job required')
            return os.fdopen(fd, 'rb')
        except BaseException:
            os.close(fd)
            raise
    # Replacing a record changes its inode. Keep the lock on a stable sibling.
    with checked(f'.{job}.lock', os.O_CREAT) as lock:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        # A crash after link() can leave two names for the completed record.
        # Only the lock owner ever creates or removes this reserved staging name.
        try:
            os.unlink(f'.{job}.pending', dir_fd=directory)
        except FileNotFoundError:
            pass
        if create_due is None:
            with checked(f'{job}.rbs') as record:
                grant, due, seen, state = _read(record.fileno(), job)
            if state != WAITING:
                return ('denied', 'waiting', 'uncertain', 'done')[state], None
        else:
            grant, due, seen = current, create_due, 0
        request = struct.pack('<19Q', *grant, *current, job, due, now, seen, int(revoked))
        result = sp.check_output([binaries/'rbd-desk', '--schedule-check'], input=request, timeout=3)
        if result not in (b'\0', b'\1', b'\2'):
            raise ValueError('invalid schedule decision')
        state = result[0]
        _save(directory, grant, job, due, max(now,seen), state, create_due is not None)
        if state != CLAIMED:
            return ('denied', 'waiting')[state], None
        reply = _start(binaries)
        _save(directory, grant, job, due, max(now,seen), DONE)
        return 'started', reply

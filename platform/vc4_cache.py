"""Configure a private Bootstrapo VC4 cache in the unprivileged game launcher."""
from pathlib import Path
import hashlib, os, re, stat, sys

def configure(env, root, game, driver):
    root=Path(root)
    if not root.is_absolute() or root.resolve(strict=True)!=root or not re.fullmatch(r"[A-Za-z0-9_-]{1,48}",game):
        raise ValueError("expected a real absolute cache root and a short game ID")
    digest=hashlib.sha256()
    with open(driver,"rb") as f:
        for block in iter(lambda:f.read(65536),b""):
            digest.update(block)
    name=game+"-"+digest.hexdigest()
    flags=os.O_RDONLY|os.O_DIRECTORY|os.O_NOFOLLOW|os.O_CLOEXEC
    def validate(fd):
        s=os.fstat(fd)
        if s.st_uid!=os.geteuid() or stat.S_IMODE(s.st_mode)!=0o700:
            raise PermissionError("VC4 cache must be private and owned by the game user")
    fd=os.open(root,flags)
    try:
        validate(fd)
        try:
            os.mkdir(name,0o700,dir_fd=fd)
        except FileExistsError:
            pass
        child=os.open(name,flags,dir_fd=fd)
        try:
            validate(child)
        finally:
            os.close(child)
    finally:
        os.close(fd)
    env.pop("BOOTSTRAPO_VC4_PIPELINE_CACHE_DISABLE",None)
    env["BOOTSTRAPO_VC4_PIPELINE_CACHE_DIR"]=str(root/name)

if __name__=="__main__":
    if os.geteuid()==0 or len(sys.argv)<5 or not os.path.isabs(sys.argv[4]):
        raise SystemExit("as game user: vc4_cache.py ROOT GAME_ID DRIVER /path/to/game [args...]")
    configure(os.environ,*sys.argv[1:4])
    os.execv(sys.argv[4],sys.argv[4:])

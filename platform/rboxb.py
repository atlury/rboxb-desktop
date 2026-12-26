"""Resolve shared applet sources from one immutable Git tree, ignoring working files."""
from contextlib import contextmanager
from pathlib import Path
import io, runpy, shutil, subprocess, tarfile, tempfile

CLI=Path(__file__).resolve().parents[2]/"rboxb"
REVISION="b1792859e9a660383ebff212717296084564f1d2"

@contextmanager
def sources(*paths,repository=CLI,revision=REVISION):
    archive=subprocess.check_output(["git","--no-replace-objects","-C",repository,"archive",revision,*paths],timeout=30)
    with tempfile.TemporaryDirectory() as tmp, tarfile.open(fileobj=io.BytesIO(archive)) as tar:
        root=Path(tmp).resolve()
        for entry in tar:
            if entry.isdir(): continue
            dest=root/entry.name
            if not entry.isfile() or not dest.resolve().is_relative_to(root):
                raise ValueError(entry.name)
            dest.parent.mkdir(parents=True,exist_ok=True)
            with dest.open("xb") as out:
                shutil.copyfileobj(tar.extractfile(entry),out)
            if entry.mode & 0o100: dest.chmod(0o700)
        yield root

def include(pkg,group):
    with sources("linux/components.py") as root:
        files=runpy.run_path(str(root/"linux/components.py"))[group]
    paths=[(mod if "/" in mod else "linux/"+mod)+".blood" for mod in files]
    with sources(*paths) as root:
        for path in paths:
            with (pkg/Path(path).name).open("xb") as dst:
                dst.write((root/path).read_bytes())

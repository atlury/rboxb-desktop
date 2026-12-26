"""One user, one private desktop, one mutually pinned SSH subsystem."""
import argparse, asyncio as aio, contextlib, os, re, resource, socket, stat, struct, subprocess, sys
from pathlib import Path

MAX=1048576
U32=struct.Struct(">I")
PAIR=struct.Struct(">II")
EDIT=struct.Struct(">BIII")
RGB=320*180*3
PCM=4800*4
BASE=Path(__file__).resolve().parent

def require(ok):
    if not ok: raise ValueError("Invalid remote session data")

def components(data):
    require(52<=len(data)<=MAX and data[:4]==b"RBS1")
    out=[]
    i=4
    while i<len(data):
        require(i+4<=len(data) and len(out)<28)
        n=struct.unpack_from("<I",data,i)[0]
        i+=4
        require(44<=n<=131072 and i+n<=len(data) and data[i:i+4]==b"RBV1")
        out.append(data[i:i+n])
        i+=n
    require(out[0][4:8]==struct.pack("<HH",1280,800))
    return out

def common(a,b,limit,tail=False):
    # Find unchanged ends in logarithmically many native byte comparisons.
    lo,hi=0,limit+1
    while lo+1<hi:
        mid=(lo+hi)//2
        if (a[-mid:]==b[-mid:] if tail else a[:mid]==b[:mid]): lo=mid
        else: hi=mid
    return lo

def delta(old,new):
    edits=bytearray()
    for i,b in enumerate(new):
        if b in old:
            edits+=EDIT.pack(old.index(b),len(b),0,0)
            continue
        index=i if i<len(old) else 255
        a=old[i] if index!=255 else b""
        n=min(len(a),len(b))
        left=common(a,b,n)
        right=common(a,b,n-left,True)
        edits+=EDIT.pack(index,left,right,len(b)-left-right)
        edits+=b[left:len(b)-right]
    return edits

def restore(old,edits,metadata=False):
    i=count=0
    out=bytearray(b"RBS1")
    while i<len(edits):
        require(i+EDIT.size<=len(edits) and count<28)
        k,left,right,n=EDIT.unpack_from(edits,i)
        i+=EDIT.size
        require(k==255 or k<len(old))
        a=old[k] if k!=255 else b""
        size=left+right+n
        require(left+right<=len(a) and i+n<=len(edits))
        if metadata:
            require(i+n==len(edits) and 2<=size<=65536)
            return a[:left]+edits[i:i+n]+a[len(a)-right:]
        require(44<=size<=131072 and len(out)+4+size<=MAX)
        out+=struct.pack("<I",size)+a[:left]+edits[i:i+n]+a[len(a)-right:]
        count+=1
        i+=n
    require(not metadata and count)
    return bytes(out)

def private(path):
    st=path.lstat()
    require(stat.S_ISDIR(st.st_mode) and st.st_uid==os.geteuid() and not st.st_mode&0o077)

def opened(path,secret=True,dir_fd=None):
    fd=os.open(path,os.O_RDONLY|os.O_NOFOLLOW|os.O_NONBLOCK|os.O_CLOEXEC,dir_fd=dir_fd)
    with contextlib.ExitStack() as stack:
        stack.callback(os.close,fd)
        st=os.fstat(fd)
        require(stat.S_ISREG(st.st_mode) and st.st_uid==os.geteuid() and st.st_nlink==1
                and not st.st_mode&(0o077 if secret else 0o022))
        stream=os.fdopen(fd,"rb")
        stack.pop_all()
        return stream

def keys(args):
    d=args.identity
    d.mkdir(mode=0o700)
    seed=os.urandom(32)
    pub=subprocess.check_output([args.bin/"rbd-link","public"],input=seed,timeout=15)
    require(len(pub)==1952)
    for path,data in [(d/"seed",seed),(d/"public",pub)]:
        with path.open("xb") as f:
            f.write(data)
            f.flush()
            os.fsync(f.fileno())

async def stop(p):
    if p.returncode is not None: return
    # A cancelled viewer can leave a full stdout pipe. Drain while reaping.
    async def reap():
        while await p.stdout.read(65536): pass
        await p.wait()
    with contextlib.suppress(ProcessLookupError): p.terminate()
    try: await aio.wait_for(reap(),2)
    except aio.TimeoutError:
        with contextlib.suppress(ProcessLookupError): p.kill()
        await aio.wait_for(reap(),3)

@contextlib.asynccontextmanager
async def child(*args,**opts):
    p=await aio.create_subprocess_exec(*args,stdin=aio.subprocess.PIPE,stdout=aio.subprocess.PIPE,**opts)
    try: yield p
    finally: await stop(p)

class Output:
    """One frame and its drain own the writer together."""
    def __init__(self,writer):
        self.writer=writer
        self.lock=aio.Lock()

    async def write(self,b):
        async with self.lock:
            await write(self.writer,b)

async def write(w,b):
    if isinstance(w,Output):
        return await w.write(b)
    w.write(b)
    await aio.wait_for(w.drain(),10)

async def send(w,kind,payload=b""):
    require(len(payload)<=MAX+65536)
    await write(w,U32.pack(len(payload)+1)+kind+payload)

async def packet(r):
    first=await r.readexactly(1)
    n=U32.unpack(first+await aio.wait_for(r.readexactly(3),10))[0]
    require(0<n<=MAX+65537)
    data=await aio.wait_for(r.readexactly(n),15)
    return data[:1],data[1:]

@contextlib.asynccontextmanager
async def channel(args,conn):
    private(args.identity)
    with opened(args.identity/"seed") as f,opened(args.peer,False) as g:
        seed=f.read(33)
        pin=g.read(1953)
    require(len(seed)==32 and len(pin)==1952)
    conn.setblocking(True)
    conn.setsockopt(socket.IPPROTO_TCP,socket.TCP_NODELAY,1)
    for opt in (socket.SO_RCVTIMEO,socket.SO_SNDTIMEO):
        conn.setsockopt(socket.SOL_SOCKET,opt,struct.pack("@ll",10,0))
    fd=conn.fileno()
    async with child(args.bin/"rbd-link",args.mode,pass_fds=(fd,)) as p:
        conn.close()
        await write(p.stdin,seed+pin+U32.pack(fd))
        del seed
        require(await aio.wait_for(p.stdout.readexactly(4),15)==b"RBD1")
        yield p.stdout,p.stdin
        p.stdin.close()
        require(await aio.wait_for(p.wait(),3)==0)

async def race(*coroutines):
    jobs=[aio.create_task(c) for c in coroutines]
    try:
        done,_=await aio.wait(jobs,return_when=aio.FIRST_COMPLETED)
        for task in done: task.result()
    finally:
        for task in jobs: task.cancel()
        await aio.gather(*jobs,return_exceptions=True)

def command(raw):
    require(0<len(raw)<=96 and all(32<=b<=126 for b in raw))
    # No filesystem, raw service, capture, shell or system-wide input requests.
    if re.fullmatch(rb"pointer [0-9]{1,4} [0-9]{1,3}",raw):
        _,x,y=raw.split()
        require(int(x)<1280 and int(y)<800)
    else:
        require(re.fullmatch(rb"(?:up|down|cancel|close|tray|palette|deskbar|alttab|max|min|restore|save|undo|previous|next|snap [lr]|workspace [1-4]|open [A-Za-z0-9 -]{1,32}|key (?:.|enter|esc|backspace|space|left|right|up|down|home|end)|(?:click|type) [0-9]+\.[0-9]+ .+)",raw))
    return raw+b"\n"

def clip(d):
    # Only this account's two fixed, linked-by-duration media files.
    with contextlib.ExitStack() as stack:
        fd=os.open(d,os.O_DIRECTORY|os.O_NOFOLLOW|os.O_CLOEXEC)
        stack.callback(os.close,fd)
        st=os.fstat(fd)
        require(st.st_uid==os.geteuid() and not st.st_mode&0o077)
        a=stack.enter_context(opened("Clip.wav",dir_fd=fd))
        b=stack.enter_context(opened("Clip.rgb",dir_fd=fd))
        before=[os.fstat(f.fileno()) for f in (a,b)]
        n=before[0].st_size-44
        require(PCM<=n<=300*PCM and n%PCM==0 and before[1].st_size==n//PCM*RGB)
        require(a.read(44)==struct.pack("<4sI8sIHHIIHH4sI",b"RIFF",n+36,b"WAVEfmt ",16,1,2,48000,192000,4,16,b"data",n))
        for i in range(n//PCM):
            data=a.read(PCM)+b.read(RGB)
            require(len(data)==PCM+RGB)
            for f,old in zip((a,b),before):
                st=os.fstat(f.fileno())
                require((st.st_mtime_ns,st.st_ctime_ns)==(old.st_mtime_ns,old.st_ctime_ns))
            yield data

class Session:
    def __init__(self,args,proc,r,w):
        self.args,self.p,self.r,self.w=args,proc,r,Output(w)
        self.commands=Output(proc.stdin)
        self.dirty=aio.Event()
        self.dirty.set()
        self.ack=aio.Event()
        self.ack.set()
        self.version=0
        self.pending=None
        self.play=aio.Event()
        self.media_credit=aio.Queue(3)
        self.issued=self.received=0
        self.live_used=self.dismissed=False
        self.producer=None

    async def events(self):
        # One snapshot request, one commit of both the screen and its tree.
        frame=tree=None
        while True:
            line=await self.p.stdout.readline()
            if not line: raise EOFError("session closed")
            if line.startswith(b"screen rbs1 "):
                require(self.pending is not None and frame is None and re.fullmatch(rb"screen rbs1 [0-9]{1,7}\n",line))
                n=int(line[12:])
                require(52<=n<=MAX)
                frame=await self.p.stdout.readexactly(n)
            elif line.startswith(b'{"window"'):
                require(self.pending is not None and frame is not None and tree is None)
                tree=line.strip()
            elif line==b"end\n":
                require(self.pending is not None)
                self.pending.set_result((frame,tree or b"{}"))
                self.pending=frame=tree=None
            elif line==b"changed\n": self.dirty.set()

    async def publish(self):
        previous=[]
        metadata=None
        while True:
            await self.dirty.wait()
            self.dirty.clear()
            self.pending=aio.get_running_loop().create_future()
            reply=self.pending
            await write(self.commands,b"snapshot\n")
            data,tree=await aio.wait_for(reply,6)
            if not data:
                # A renderer may still be committing. Never keep accepting
                # input against a permanently unavailable drawing.
                await aio.wait_for(self.dirty.wait(),5)
                continue
            current=components(data)
            if current==previous and metadata==tree: continue
            patch=delta(previous,current) if previous else data
            self.version+=1
            self.ack.clear()
            diff=delta([metadata],[tree]) if previous else tree
            full=len(patch)+len(diff)>=len(data)+len(tree)
            header=tree if full else diff
            await send(self.w,b"F" if full else b"D",PAIR.pack(self.version,len(header))+header+(data if full else patch))
            await aio.wait_for(self.ack.wait(),15)
            previous,metadata=current,tree

    async def control(self):
        while True:
            tag,data=await packet(self.r)
            if tag==b"A":
                require(not self.ack.is_set() and data==U32.pack(self.version))
                self.ack.set()
            elif tag==b"C" and self.args.control:
                await write(self.commands,command(data))
            elif tag==b"P" and self.args.media and not data:
                require(not self.play.is_set() and not self.live_used)
                self.dismissed=False
                self.play.set()
            elif tag==b"S" and self.args.media and not data:
                # An end-of-stream may cross a stop request in transit.
                self.dismissed=True
                if self.producer: self.producer.close()
            elif tag==b"J" and self.received<self.issued:
                require(data==U32.pack(self.received))
                self.received+=1
                self.media_credit.get_nowait()
                self.media_credit.task_done()
            elif tag==b"Q" and not data:
                await send(self.w,b"Q")
                return
            else: raise ValueError("Unexpected control packet")

    async def media(self):
        while True:
            await self.play.wait()
            live=self.args.media=="live"
            frames=None if live else clip(self.args.home/"notes")
            if live:
                self.live_used=True
                reader=aio.StreamReader(limit=RGB)
                self.producer,_=await aio.get_running_loop().connect_read_pipe(lambda:aio.StreamReaderProtocol(reader),sys.stdin.buffer)
            try:
                while True:
                    await aio.wait_for(self.media_credit.put(None),10)
                    if self.dismissed: break
                    if live:
                        try: data=await aio.wait_for(reader.readexactly(RGB),10)
                        except aio.IncompleteReadError as e:
                            require(self.dismissed or not e.partial)
                            break
                        if self.dismissed: break
                    else:
                        data=next(frames,None)
                        if data is None: break
                    index=self.issued
                    self.issued+=1
                    await send(self.w,b"V" if live else b"M",U32.pack(index)+data)
            finally:
                if live:
                    self.producer.close()
                    self.producer=None
                else: frames.close()
            self.media_credit.get_nowait()
            self.media_credit.task_done()
            await aio.wait_for(self.media_credit.join(),10)
            self.play.clear()
            await send(self.w,b"E")

async def serve(args,r,w):
    require(await aio.wait_for(packet(r),70)==(b"B",b""))
    private(args.home)
    private(args.home/"notes")
    env=dict(HOME=str(args.home),LC_ALL="C",RBD_NOTIFY="1",PATH="/usr/bin:/bin")
    async with child(args.bin/"rbd-session","--virtual",cwd=args.home,env=env) as p:
        s=Session(args,p,r,w)
        await send(w,b"H",bytes([args.control,{None:0,"clip":1,"live":2}[args.media]]))
        await race(s.events(),s.publish(),s.control(),s.media())

async def present(view,r,w):
    await write(view.stdin,b"RBF1")
    version=0
    tag,policy=await aio.wait_for(packet(r),10)
    require(tag==b"H" and len(policy)==2 and policy[0]<=1 and policy[1]<=2)
    await send(w,tag,policy)
    metadata=b""
    previous=[]
    while True:
        tag,data=await packet(r)
        if tag==b"Q" and not data: return
        if tag in (b"F",b"D"):
            require(len(data)>=8)
            seq,n=PAIR.unpack_from(data)
            require(seq==version+1 and n<=65536 and 8+n<=len(data))
            body=data[8+n:]
            tree=data[8:8+n]
            if tag==b"D":
                require(previous)
                body=restore(previous,body)
                tree=restore([metadata],tree,True)
            metadata=tree
            previous=components(body)
            version=seq
            await write(view.stdin,struct.pack("<I",len(body))+body)
            pixels=await aio.wait_for(view.stdout.readexactly(1280*800*4),10)
            # This output never goes onto the remote connection.
            await write(w,U32.pack(9+len(tree)+len(pixels))+b"R"+PAIR.pack(seq,len(tree))+tree+pixels)
        else:
            require((tag==b"M" and policy[1]==1 and len(data)==4+PCM+RGB)
                    or (tag==b"V" and policy[1]==2 and len(data)==4+RGB)
                    or (tag==b"E" and policy[1] and not data))
            await send(w,tag,data)

async def browser(args,r,w):
    # A single loopback viewer. The URL fragment is never sent in a GET.
    token=os.urandom(32).hex()
    finished=aio.get_running_loop().create_future()
    claimed=False
    ready=False
    w=Output(w)
    clients=set()
    async def http(reader,writer):
        nonlocal claimed,ready
        task=aio.current_task()
        if len(clients)>=12:
            writer.close()
            return
        clients.add(task)
        owner=False
        try:
            head=await aio.wait_for(reader.readuntil(b"\r\n\r\n"),5)
            rows=head[:-4].decode("ascii").split("\r\n")
            fields={}
            for line in rows[1:]:
                name,sep,value=line.partition(":")
                name=name.lower()
                require(sep and name not in fields)
                fields[name]=value.strip()
            require(fields.get("host")==host and "transfer-encoding" not in fields)
            header=(b"HTTP/1.1 200 OK\r\nConnection: close\r\nCache-Control: no-store\r\n"
                    b"X-Content-Type-Options: nosniff\r\nReferrer-Policy: no-referrer\r\n"
                    b"Content-Security-Policy: default-src 'none'; script-src 'self'; "
                    b"style-src 'unsafe-inline'; connect-src 'self'; media-src blob:; frame-ancestors 'none'\r\n")
            if rows[0] in ("GET / HTTP/1.1","GET /viewer.js HTTP/1.1","GET /web-controls.js HTTP/1.1"):
                js=rows[0]!="GET / HTTP/1.1"
                body=(BASE/(rows[0].split()[1][1:] if js else "viewer.html")).read_bytes()
                await write(writer,header+b"Content-Type: "+(b"text/javascript" if js else b"text/html; charset=utf-8")+b"\r\n\r\n"+body)
                return
            require(fields.get("origin")=="http://"+host and fields.get("authorization")=="Bearer "+token)
            size=int(fields.get("content-length","0"))
            if rows[0]=="POST /view HTTP/1.1" and not claimed and size==0:
                owner=claimed=True
                await send(w,b"B")
                ready=True
                await write(writer,header+b"Content-Type: application/octet-stream\r\n\r\n")
                async with child(args.bin/"rbd-view") as view:
                    await race(present(view,r,writer),reader.read(1))
            elif rows[0]=="POST /event HTTP/1.1" and ready and 1<=size<=97:
                data=await aio.wait_for(reader.readexactly(size),3)
                require(data[0:1] in (b"A",b"C",b"P",b"S",b"J",b"Q"))
                await send(w,data[:1],data[1:])
                await write(writer,header+b"Content-Length: 0\r\n\r\n")
        except (ValueError,ConnectionError,aio.IncompleteReadError,aio.LimitOverrunError,aio.TimeoutError) as error:
            if owner and not finished.done(): finished.set_exception(error)
        finally:
            writer.close()
            if owner and not finished.done(): finished.set_result(None)
            clients.discard(task)
    server=await aio.start_server(http,"127.0.0.1",0,limit=8192,start_serving=False)
    host="127.0.0.1:"+str(server.sockets[0].getsockname()[1])
    async with server:
        await server.start_serving()
        print("http://"+host+"/#"+token,flush=True)
        try:
            done,_=await aio.wait([finished],timeout=60)
            if not done and not claimed: raise aio.TimeoutError()
            await finished
        finally:
            for task in list(clients): task.cancel()
            await aio.gather(*clients,return_exceptions=True)

async def connect(args):
    loop=aio.get_running_loop()
    server=args.mode=="server"
    address=(args.address,args.port)
    if server:
        private(args.home)
        with socket.socket() as listener:
            listener.setblocking(False)
            listener.bind(address)
            listener.listen(1)
            print("listening",*listener.getsockname(),flush=True)
            conn,_=await loop.sock_accept(listener)
    else:
        conn=socket.socket()
        conn.setblocking(False)
        await aio.wait_for(loop.sock_connect(conn,address),10)
    with conn:
        async with channel(args,conn) as (r,w):
            if server: await serve(args,r,w)
            else: await browser(args,r,w)

if __name__=="__main__":
    parser=argparse.ArgumentParser()
    parser.add_argument("mode",choices=["keys","server","client"])
    parser.add_argument("--bin",type=Path,required=True)
    parser.add_argument("--identity",type=Path,required=True)
    parser.add_argument("--peer",type=Path)
    parser.add_argument("--home",type=Path)
    parser.add_argument("--address",default="127.0.0.1")
    parser.add_argument("--port",type=int,default=9027)
    parser.add_argument("--control",action="store_true")
    parser.add_argument("--media",choices=["clip","live"])
    args=parser.parse_args()
    args.bin=args.bin.resolve(strict=True)
    resource.setrlimit(resource.RLIMIT_CORE,(0,0))
    os.umask(0o077)
    if os.geteuid()==0: parser.error("Use an unprivileged account")
    if args.mode=="keys": keys(args)
    else:
        if not args.peer or not 0<=args.port<=65535: parser.error("Specify --peer and a valid port")
        if args.mode=="server":
            if not args.home: parser.error("Specify --home for the session")
            args.home=args.home.absolute()
        elif args.media or args.control: parser.error("Only the server grants input or media access")
        try: aio.run(connect(args))
        except (ValueError,OSError,aio.IncompleteReadError,EOFError,aio.TimeoutError):
            sys.exit("Remote session refused or interrupted")

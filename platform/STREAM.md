# Native rendering and placement

Use `rbd-stream` for a single trusted workload on a private connection.
This optional Blood executable shares the desktop's [rasterizer](../src/replay.blood)
and the [pinned SSH implementation](channel.blood). Neither end needs a browser,
Python runtime, external codec or inference library. The output is a stream of
display-ready RGBA buffers for a local presenter. The ordinary local desktop
does not start a listener. The existing Linux desktop still uses its OS adapters.

## Choosing a location

| Host policy | Endpoint policy | Desktop drawing | Already rendered pixels |
|---|---|---|---|
| private | exact or draw | Host rasterizes, sends pixels | Exact |
| share | exact | Host rasterizes, sends pixels | Exact |
| share | draw | Client rasterizes the authorized drawing | Exact |
| private or share | auto | Host rasterizes unless it grants share | Adaptive 2× reduction and reconstruction when useful |
| private or share | edge | Host rasterizes unless it grants share | Force 2× reduction and reconstruction for even dimensions |

Choose **private** when the source drawing must remain on the server.
A shared drawing can reveal text and objects that are clipped or covered on
screen. A private stream still shows everything visible on the desktop.
**exact** is the conservative choice for measurements, text and design work.
The sender never applies the lossy path to a drawing record. A raw RGBA stream
cannot distinguish text from video, so use exact when the distinction matters.
The receiver can request drawing permission but cannot grant it to itself.

Placement is per connection and per record. A server can produce both a chart
as a display list and a rendered viewport as pixels. The same client can draw
the former and upscale the latter. The application, data processing and input
authority stay with the account running the server. Placing a full third-party
application or GPU virtual machine in the cloud is a separate deployment task.

## Build and provision

Run `sh verify.sh`, then select the pinned Blood toolchain and optional ARM64
builder from [the Pi guide](PI.md#build). The build helper reads five Blood
modules from the adjacent rboxb repository at the revision in [link.py](link.py).
It runs the native test suite before publishing the host executable.

```sh
python3 -B platform/link.py bin --stream
python3 -B platform/link.py bin/arm64 --stream --pi
```

Run as an ordinary user. On **each** machine create a fresh private directory
with a trusted parent. Use a different identity at each end. The seed is
unencrypted. Only exchange the 1952-byte public files through a previously
authenticated channel. Install the other account's verified public file as
`peer.pub` owned by the local account with mode 0600. Never share a seed.
These commands assume the native binary is on PATH.

```sh
umask 077
mkdir -m 700 "$HOME/.rbd-stream"
cd "$HOME/.rbd-stream"
(set -C && rbd-stream identity 3>seed >public)
```

The launcher preopens the 32-byte seed on fd 3 and the peer public file on
fd 4. Keep this directory private and free of symlinks. The program checks
the open files for owner, length, link count, type and permissions. It disables
core dumps for identity and network modes. Delete incomplete provisioning
artifacts before generating a replacement identity in a fresh directory.

## Render a workload

Use the server's specific private IPv4 address at both ends. The first
command waits up to 60 seconds for one peer. Use a fresh server for each
connection. On the producer, from its private directory, run

```sh
rbd-stream host "$IP" 9028 private --stats 3<seed 4<peer.pub <work.frames
```

On the endpoint run

```sh
rbd-stream view "$IP" 9028 exact 3<seed 4<peer.pub >received.frames
```

Switch the host to `share` and the endpoint to `draw` to place authorized
rasterization on the client. For a high-motion pixel producer use `auto`.
The optional host statistics show the sequence, actual wire representation,
transmitted dimensions, payload bytes and microseconds through the receive
acknowledgement. These exclude input acquisition and physical presentation.
A private host sends compressed rendered pixels even if the peer requests draw.

A local producer writes one little-endian 32-bit length followed by one record.
The length excludes its own four bytes. The stream may start with a single
`RBF1` marker. Supported record bodies are

* `RBA1`, little-endian u16 width and height, then tightly packed RGBA8 in
  top-to-bottom order. A renderer should supply fully composed opaque pixels.
* [RBV1 or RBS1](VIEWS.md) for a window or workspace. The independent stream
  renderer accepts up to 3840 × 2160 and retains the per-list and drawing work
  limits. The current interactive virtual session is 1280 × 800.

Outputs use the same length framing with RBA1 records. Display only complete
records. A stream can be piped directly into a Blood consumer. For an exact
reference and for a local round trip on an even-sized input use

```sh
rbd-stream local <work.frames >reference.frames
rbd-stream half <work.frames | rbd-stream upscale >reconstructed.frames
```

## Interactive virtual session

The two SSH subsystems are distinct. A `host` cannot be controlled by a
`drive` client. Starting `desk` explicitly enables input and grants the peer
the ability to edit and save within this disposable virtual session. Use a
dedicated Linux account and private working directory. The operator starts
the virtual desktop locally. The stream connects only to its private pipes.
With BIN pointing to the Linux binaries, run from the private directory

```sh
umask 077
mkdir -m 700 work work/notes
mkfifo -m 600 work/control
cd work
HOME="$PWD" RBD_NOTIFY=1 "$BIN/rbd-session" --virtual <control |
  "$BIN/rbd-stream" desk "$IP" 9028 share 3<../seed 4<../peer.pub >control
```

From the client's private directory run

```sh
rbd-stream drive "$IP" 9028 draw 3<seed 4<peer.pub >desktop.frames 2>controls.jsonl
```

Enter one command per line on stdin. For example, enter `open DeskCalc`,
wait for its tree and use `click 4.2 7` with the actual frame from that tree.
Each later click needs the updated frame. The console also accepts `key`,
versioned `type`, `pointer`, `down`, `up`, `cancel`, `workspace` and selected
desktop shortcuts. A transport acknowledgement confirms forwarding only.
Check the next tree for the result. In shared drawing mode stderr carries the
tree or an empty object for each output frame. Errors also use stderr. Keep
both outputs private. Use `detach` or EOF to end the session after saving.
There is one in-flight input and one in-flight frame. A quiet session waits on
events. No application commands are sent to the physical desktop.

## Limits and evidence

Changed lists reuse common ends of the last acknowledged list. Pixel frames
choose per row among the preceding frame, the preceding row, literal and
repeated runs, or raw bytes. The whole frame falls back to raw when packing
does not save space. Sequence, shape, bounds and reference checks precede
publication. A missing or invalid record terminates the connection.

In auto mode two consecutive acknowledgements slower than 50 ms switch
eligible pixels to half width and half height. Twelve under 22 ms restore
full resolution. If two slow reduced frames save less than one eighth of the
prior delay, back off for 120 frames. Odd sizes stay exact. The reduction
uses a 2×2 area average. On the client, [the filter](edge.blood) uses the
low-resolution feature and subpixel output approach from
[Shi et al.](https://arxiv.org/abs/1609.05158). This small custom CPU model
uses tied directional filters, two learned integer slopes and a learned hinge.
[The offline fit](../tests/edge_fit.blood) uses synthetic ramps and edges.
It yields 24, 56 and 74. Paired residuals preserve each 2×2 mean. Output
scratch space is two rows, at most 30,720 bytes, in addition to the current
and reference images and transport buffers. No NPU runtime, external weights,
pretrained ESPCN or FSRCNN checkpoint is involved.

This is for private evaluation. One connection has a 1 GiB application frame
budget and uses mutually pinned ML-DSA-65, ML-KEM-768 and the existing SSH
session cipher. There is no fallback or rekey. Sockets use monotonic deadlines
for active transfers. Dedicated output pipes use nonblocking writes. A blocked
filesystem or kernel can still stall a process. There is no audio multiplexing
on this path, automatic cloud provisioning, tenant broker, built-in display
window or production cryptographic certification. See [measured results](../RESULTS-SESSION.txt).

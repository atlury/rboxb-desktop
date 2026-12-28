# Native rendering and placement

Use `rbd-stream` for a single trusted workload on a private connection.
This optional Blood executable shares the desktop's [rasterizer](../src/replay.blood)
and the [pinned SSH implementation](channel.blood). Neither end needs a browser,
external codec or inference library. The output is a stream of
display-ready RGBA buffers with optional synchronized PCM for a local presenter. The ordinary local desktop
does not start a listener. The existing Linux desktop still uses its OS adapters.

## Transport handoff

For host, view, desk or drive, substitute **fd 7** for the IP address and port to use a connected, ordered SOCK_STREAM provided by a trusted local launcher. Keep the identity on 3, the pinned peer key on 4 and any live media feeds on 5 and 6. Hand off a dedicated socket and close the launcher's copy. The program sets nonblocking mode. It rejects datagram sockets and other descriptor numbers. Both parties still complete the same pinned SSH handshake and negotiate the desktop subsystem. A wrong pin or interrupted stream ends the session. There is no unencrypted fallback.

Use the --stream --fd-only build of platform/link.sh to produce **rbd-stream-fd** for supervised deployments. It accepts only the socket handoff. The ordinary build also offers direct TCP through the shared service endpoint. For the fd 7 path, the [optional Blood transport workers](https://github.com/atlury/rboxb-services/blob/8e6c6bd46212073be84e8dd194fc0eb6466039c3/NETWORK.md) implement a single-stream QUIC v1 profile, an RTP/RTCP RIST profile with private delivery credit, Linux Homa RPCs and software iWARP Send. These are experimental profiles for provisioned endpoints. The desktop has no provider discovery or automatic protocol downgrade.

A trusted launcher creates a private Unix stream pair. Give one end to rbd-stream on 7 and the other to the chosen worker on 3. The worker also needs its own network socket on 4. Use the linked per-worker contract for descriptor 5. QUIC requires a separate pinned ML-DSA identity for TLS. Keep the inner SSH channel and its own identity in every case. Supervise both processes, close redundant descriptors and terminate the pair on errors. The standard Pi trial starts no network worker.

## Separate audio output

The default ARM64 presenter compiles the PCM implementation from the pinned services project. Use the following builds to isolate audio access in its own process.

    bash platform/services.sh bin/arm64 --pi
    bash platform/present.sh bin/arm64 --pi --audio-service

An ordinary user launches rbd-audio with the fixed route **hdmi** or **null**. A trusted supervisor supplies a connected Unix SOCK_SEQPACKET pair. Give the worker fd 3 and the rbd-present-ipc process fd 4. Keep the presentation window on fd 3 of the presenter and stream input on stdin. Close the supervisor's copies. The presenter sends 48 kHz stereo S16LE samples, waits at most 500 ms per acknowledgement and follows the worker's played frame count. If an active consumer stops communicating for five seconds the worker exits. The separate presenter has no ALSA dependency. Provide a clean audio configuration to the worker. The null route is for testing only.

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
**planes** requests exact pixels with an optional lossless byte-plane codec.
Use it only with a matching host. The client sends `BP1` in place of the
one-byte policy. A host that does not recognize it rejects the request.
Rows may use a median edge predictor (`0xc000`) or XOR with the previous
frame (`0xc001`). Each RGBA plane encodes runs of 1–128 bytes. The high
bit selects a repeated byte and the low seven bits store the count minus
one. The encoder keeps the shortest representation. The original modes
retain the original row grammar.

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
builder from [the Pi guide](PI.md#build). The [build helper](link.sh) imports the nine Blood modules in `DESKTOP_CHANNEL`
from rboxb. Both stream targets also import `endpoint.blood` from rboxb-services.
The [source loader](rboxb.sh) uses [the two pinned revisions](revisions.sh).
It runs the native test suite before publishing the host executable.

```sh
bash platform/host.sh bin/rbd-host
bash platform/host.sh bin/arm64/rbd-host --pi
bash platform/link.sh bin --stream
bash platform/present.sh bin
bash platform/link.sh bin/arm64 --stream --pi
bash platform/present.sh bin/arm64 --pi
bash platform/session.sh bin/arm64/rbd-session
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

Video-only outputs use the same length framing with RBA1 records. Display only complete
records. A stream can be piped directly into a Blood consumer. For an exact
reference and for a local round trip on an even-sized input use

```sh
rbd-stream local <work.frames >reference.frames
rbd-stream half <work.frames | rbd-stream upscale >reconstructed.frames
```

## Interactive virtual session

The input and view-only SSH subsystems are distinct. A `host` cannot be controlled by a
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
tree or an empty object for each picture update. Errors also use stderr. Keep
both outputs private. Use `detach` or EOF to end the session after saving.
There is one in-flight input and one in-flight frame. A quiet session waits on
events. No application commands are sent to the physical desktop.

## Native presentation windows

Pipe the endpoint's stdout to a separate local process. The presenter reads
complete records from stdin and takes no network address or SSH key. It never
forwards pointer or keyboard events. Keep the input console on the authenticated
`drive` process if the operator has granted interactive access.

On Apple silicon the presenter opens a resizable AppKit window and preserves
the picture's aspect ratio. Each presenter has its own window and audio engine.
For example, view a saved workspace and keep its last frame visible with

```sh
rbd-stream local <work.frames | rbd-present --hold
```

To watch an interactive virtual desktop as you enter commands, use

```sh
rbd-stream drive "$IP" 9028 draw 3<seed 4<peer.pub 2>controls.jsonl |
  rbd-present
```

By default a clean EOF drains queued media and closes the view. Use
`--hold` only when the last picture should stay visible. Closing the
window cancels the local presentation. Save work and enter `detach` before
closing an interactive session. Check the status of both processes in a
pipeline. A reader cannot distinguish an upstream failure between complete
records from a normal EOF.

On the Zero 2 W, start a separate local session with `rbd-session --view-trial`
or use `--view-headless` for testing. The trial needs the same display and
input permissions as the [Pi desktop](PI.md). Never run two display owners
on a seat. The local supervisor passes opposite ends of a private
`AF_UNIX SOCK_SEQPACKET` socket pair as fd 3 to the session and `rbd-present`.
Close duplicate ends after launch. Keep session stdin for local desktop
control and connect the presenter's stdin to the output of `rbd-stream`.
The [integration test](../tests/presentation_test.sh) demonstrates the
descriptor arrangement. The presenter reuses the existing RBD2 client ABI.
Its 640 × 480 window fits the source with nearest-neighbor sampling and black
borders. It exposes a read-only **Remote view** label. It shares the external
surface slot with the Vulkan client, so choose one per session. Only the game
mode can capture input or ask for direct scanout.

## Picture and sound

The **host/view** pair can opt into `rbd-media-v1`. Select `--av` on both
peers and on the presenter. A mismatch ends negotiation. The interactive
**desk/drive** pair uses a separate opt-in protocol described below. Neither
path captures the microphone or system audio.

### Interactive app audio

Start from the same private working directory and control pipe as the
[interactive example](#interactive-virtual-session). Have a trusted launcher
connect two dedicated, read-only audio pipes on file descriptors 5 and 6.
For named pipes, create them under the private directory with mode 0600 and
start the two producers alongside the session. Opening a FIFO waits for
a writer. Each writer supplies interleaved stereo signed 16-bit little-endian
PCM at 48 kHz. A producer can close its pipe when finished.

```sh
HOME="$PWD" RBD_NOTIFY=1 "$BIN/rbd-session" --virtual <control |
  "$BIN/rbd-stream" desk "$IP" 9028 share --mix 3<../seed 4<../peer.pub 5<first.pcm 6<second.pcm >control
```

For one producer use `--live` on the server and omit fd 6. On the client
use `--live` for either case.

```sh
rbd-stream drive "$IP" 9028 draw --live 3<seed 4<peer.pub 2>controls.jsonl |
  rbd-present --live
```

The [mixer](mixer.blood) adds corresponding left and right samples separately
with saturation. It allows 8 ms for initial alignment. Each packet uses the larger
available input, bounded to 240–1,920 stereo frames (5–40 ms). Only missing
samples within that interval are silent. Incomplete stereo frames carry
over to the next packet. An incomplete
sample frame at EOF stops the session. There is no resampling or drift
correction. Use producers sharing the same clock when relative timing matters.

The `rbd-seat-media-v1` session can update the picture without audio, carry
audio with an update or hold the previous picture while playing sound. When
both inputs are idle the audio clock pauses and input remains available.
No history, microphone or local speaker feed is forwarded. Only explicitly
connected producers are audible. Virtual Media playback remains disabled.
The same acknowledgement and session limits apply to live and view-only
streams. A slow consumer can interrupt playback.

### View-only media

Prepare a fixed-rate clip from an existing frame stream and headerless,
interleaved, signed 16-bit little-endian stereo samples at 48 kHz. At 30
pictures per second each picture has 1,600 sample frames, or 6,400 bytes.
Use an integer rate from 10 through 200 that divides 48,000. Supply finite,
independent inputs. Check the exit status before publishing a file because
a short or long audio track can be detected after earlier records were emitted.

```sh
umask 077
rbd-stream mux 30 5<sound.s16le <pictures.frames >clip.rbm
rbd-stream host "$IP" 9028 private --stats --av 3<seed 4<peer.pub <clip.rbm
```

On the Mac endpoint, or with the Pi presentation socket supplied by the
supervisor, receive the clip with

```sh
rbd-stream view "$IP" 9028 exact --av 3<seed 4<peer.pub |
  rbd-present --av --stats
```

For local playback use `rbd-stream local --av <clip.rbm | rbd-present --av`.
Start with a comfortable output volume. The Mac uses its default audio
output. The direct Pi presenter requires access to the VC4 HDMI ALSA device. Its
compositor requires no additional audio access.

Each length-prefixed media body contains `RBM1`, a little-endian u32 starting
sample index, a little-endian u32 sample-frame count, exactly four bytes per
sample frame, then an optional unframed picture body. The first index is zero.
Each subsequent index equals the preceding index plus its count. An interval
is 240–4,800 sample frames. The first picture is mandatory. Omit a later
picture to hold the last image without redrawing it. The receiver outputs
the same envelope with any picture converted to full-size RBA1. On SSH the
audio header and samples follow the 20-byte descriptor in the same channel
packet. Audio counts against channel credit and the session budget. Held
intervals do not change the image used for subsequent patches.

The first picture is submitted before playback starts. The [shared clock
and queue](player.blood) buffer up to four pictures and less than 300 ms
of scheduled sound. Late pictures can be skipped. The device plays previously
queued audio independently of drawing. A long stall can still exhaust that
queue. The presenter reports submitted pictures, skipped pictures, sample
clock progress and restarts after starvation. These counters do not measure
physical scanout or speaker latency. To measure actual skew, show a series
of isolated flashes paired with short clicks at known sample indices. Record
the display with a light sensor and the speakers with a microphone on one
calibrated clock. Compare each audio onset against the corresponding light
onset, report the sign, median and worst offset and repeat under load.
Such a measurement has yet to be made. PCM uses 192,000 bytes per second before
framing. Each interval waits for an acknowledgement, so choose intervals long
enough for the link and rendering time.

Run the optional tests from the repository root as an ordinary user. The
first command opens a Mac window. The second runs on the Pi with a temporary
headless session. Both play silence. Omit the final flag to skip device playback.

```sh
bash tests/media_test.sh bin/rbd-stream --present
RBD_HOST="$PWD/bin/arm64/rbd-host" bash tests/presentation_test.sh bin/arm64 --av
```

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

The scanline decoder checks dimensions, row alignment, prior-frame size
and the minimum and maximum encoded lengths before reserving output.
Each token must fit the remaining row. References must also fit the
previous frame. The maximum decoded RGBA frame is 33,177,600 bytes.
The build checks the run-length guard on 900 small combinations and
probes maximum dimensions and integer boundaries. Runtime tests cover
round trips, truncated input, invalid sizes and missing references.
Valid frames can expand substantially. The cap bounds a single output
buffer. Previous frames, inputs and drawing surfaces need separate memory.

This is for private evaluation. One connection has a 1 GiB application frame
budget and uses mutually pinned ML-DSA-65, ML-KEM-768 and the existing SSH
session cipher. There is no fallback or rekey. Sockets use monotonic deadlines
for active transfers. Dedicated output pipes use nonblocking writes. A blocked
filesystem or kernel can still stall a process. Automatic cloud provisioning, tenant brokering and independent cryptographic
review remain outside this evaluation. See [measured results](../RESULTS-SESSION.txt).

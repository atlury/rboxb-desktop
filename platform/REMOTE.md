# Browser prototype for a private remote desktop

For the Blood-only native streaming path, see [Native rendering and placement](STREAM.md). The limits on this page apply to the browser adapter.

This is an opt-in lab experiment for a trusted account on a private link.
The normal desktop has no listener. One unprivileged server accepts one peer
and starts one virtual desktop after both pins and the viewer are ready.
Disconnect ends that session. Save work before disconnecting. Use a dedicated
home per session and a separate Linux account per security boundary.

## Where work runs

| Work | Server | Endpoint |
|---|---|---|
| Ordinary desktop | Applications, state, focus and window layout | Blood draws text, shapes, icons and graphs. The browser displays the result and routes input |
| Local media | No access to the file | A user chooses a local file. Chrome plays its blob URL with native controls |
| Server clip | Reads the two private media files on request | Schedules stereo PCM on the audio clock and paints corresponding RGB frames, skipping late video |
| Remote GPU | A separate renderer supplies bounded frames through a pipe | Displays a viewport beside locally drawn desktop controls |

Choose placement per workload. A database service can perform joins and aggregates
near the data while a client draws the resulting chart. A CAD program could use a
local graphics engine with authorized geometry, or keep the model on a GPU VM
and publish just its viewport. Moving computation to the client requires a client
implementation and permission to send it the data. The desktop does not move
running processes, provide database connectors or virtualize a hardware GPU.

## Build

Run the normal verification, then use the pinned compiler and builder environment
from [the Pi build](PI.md#build) in the repository root. The optional SSH tool
uses [the shared Blood SSH modules](rboxb.sh)
at the same revision as Terminal and the native session. The desktop keeps
its channel and presentation logic. The same server handshake authenticates
the separate zpk service. Keep the rboxb checkout next to rboxb-desktop.
The portable desktop test targets still build independently.

```sh
sh verify.sh
bash platform/link.sh bin
bash platform/host.sh bin/rbd-host
bash tests/remote_test.sh bin/rbd-view bin/rbd-link
mkdir -p bin/arm64
bash platform/session.sh bin/arm64/rbd-session
bash platform/host.sh bin/arm64/rbd-host --pi
bash platform/link.sh bin/arm64 --pi
bash platform/arm64.sh bin/arm64 rbd-view
bash platform/diagnostics.sh bin/arm64/rboxb
```

Both machines need Bash, `platform/remote.sh`, `platform/use-host.sh` and the matching `rbd-host` and `rbd-link` binaries. Install `rbd-session` beside the root-owned `rboxb` directory on the Linux server. The client needs `rbd-view` and the three files `viewer.html`, `viewer.js` and `web-controls.js` beside `remote.sh`. Keep binary and adapter directories trusted, immutable and at matching revisions. Blood handles the OS and browser adapters, cryptographic primitives, SSH packets and desktop rasterization.

## Start a disposable session

In each account, set BIN to the absolute directory of that machine's binaries.
Use an existing private parent outside the repository for STATE. Run the first
command independently on both hosts. Transfer only the 1952-byte public file
over an independently authenticated channel. Store the other party's verified
copy as peer.pub owned by the local account, with mode 0600. Protect the
unencrypted 32-byte seed and keep both identity directories outside session homes.
Use fresh keys for trials. There is no first-use trust or key discovery.

```sh
umask 077
export RBD_HOST="$BIN/rbd-host"
bash platform/remote.sh keys --bin "$BIN" --identity "$STATE/id"
```

On Linux, set ADDRESS to the private interface's IPv4 address. Omitting the
address selects loopback. Port 9027 is the default. A service exits after one
connection, including an unsuccessful attempt.

```sh
umask 077
mkdir -m 700 "$STATE/work" "$STATE/work/notes"
bash platform/remote.sh server --bin "$BIN" --home "$STATE/work" \
    --identity "$STATE/id" --peer "$STATE/peer.pub" --address "$ADDRESS"
```

The default is view only. Add `--control` to grant input to this private desktop
for the life of the connection. This permits real edits and saves under that
Linux account. No physical pointer or system-wide input hook is involved.
Open the client on the endpoint with the same server address.

```sh
bash platform/remote.sh client --bin "$BIN" --address "$ADDRESS" \
    --identity "$STATE/id" --peer "$STATE/peer.pub"
```

Open the printed loopback URL in a trusted local browser within 60 seconds.
The fragment grants access. Keep it out of logs, shared links and screenshots.
The viewer removes it from the location bar and uses it only to authorize
same-origin requests to the local adapter. One browser can claim the stream.
Use Applications or F1, type a name, then press Enter. Controls shows the
focused window's tree. Disconnect closes the session. The browser requires a
local adapter on the endpoint. It cannot connect directly to the remote port.

## Drawing and controls

A change wakes the server. A single `snapshot` dispatch returns the workspace
and focused tree from the same event-loop turn. The first update is complete.
Subsequent updates reuse unchanged drawing slots from the preceding acknowledged
frame and send changed spans of drawing commands and JSON. A full frame wins
when smaller. One outstanding update bounds the queue. A sequence gap, invalid
record or missing acknowledgement closes the session. Reconnect with a fresh
session. The adapter rebuilds the complete drawing locally for every update.
The persistent Blood viewer reads `RBF1` followed by repeated little-endian
length and [RBS1 workspace](VIEWS.md) pairs. Only the loopback connection
carries 1280 × 800 RGBA desktop frames.

In the viewer, `rbdDesktop.tree()` returns a copy of the native focused tree.
`rbdDesktop.click(frame,id)` queues a named click when permitted. Read the next
commit to confirm it. Pointer coordinates are mapped from the canvas into
desktop pixels. Pointer capture loss cancels the gesture.

First-party pages may include [web-controls.js](web-controls.js). The page
opts in individual controls with unique `data-rbd` IDs. `rbdWeb.tree()` returns
viewport-relative CSS bounds and a one-use frame for `rbdWeb.act(frame,id)`.
Text and search fields and textareas require autocomplete off. Reading a value
requires `data-rbd-value`, and editing additionally requires `data-rbd-edit`
and a third argument containing the text. Password fields, hidden controls and
`data-rbd-private` subtrees are excluded. Authors must still label sensitive
content correctly. The adapter stays in the page and never crawls other tabs.
The optional browser test requires Chrome, a matching `chromedriver` and `curl` on `PATH`. Run `bash tests/browser_test.sh`
or pipe a fresh disposable control client's stdout into it with `--session`.

## Media and limits

Local media stays on the endpoint. On the server, choose at most one source.

* `--media clip` accepts private, single-link Clip.wav and Clip.rgb files inside
  the session's notes directory. Use a canonical 44-byte WAV header, 48 kHz
  16-bit little-endian stereo and 1 to 300 matching 100 ms RGB frames.
* `--media live` reads one stream of tightly packed 320 × 180 RGB24 frames
  on stdin from a pipe, in display order, with a nominal cadence of 10 fps.
  One frame is 172,800 bytes. The producer must handle backpressure. No audio
  accompanies this stream. Frames reach the endpoint only after a viewer request.

Close stops the media source while keeping the desktop connected. A clip can restart. A live pipe is single-use. At most three media frames await credit. Raw media costs about 1.73 MB/s for
video or 1.92 MB/s with PCM, plus framing. Desktop deltas do not compress
this media. Production WAN work needs adaptive codecs, A/V timing measurements
under loss, and a longer-lived transport.

The [SSH subsystem](https://www.rfc-editor.org/rfc/rfc4254.html#section-6.5)
is fixed to rbd-view-v1. The rboxb experimental profile uses ML-KEM-768,
mutually pinned ML-DSA-65 and AES-256-GCM inside SSH. It accepts no fallback,
shell, forwarding or PTY request. Each direction has a 256 MiB channel budget
and no rekey. Keys and emitted machine code still need independent review.
Share only whole, trusted virtual sessions. Drawings can include occluded text.
No selective redaction, persistent service, unattended access, session resume,
tenant isolation or public Internet deployment is provided.

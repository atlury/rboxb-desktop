# A session belongs to its user

The server owns application processes, input routing, focus, layout and committed
window state. A viewer can redraw an authorized window from a bounded display
list with the same fonts and icons. The control tree identifies interactive elements. Custom graphics travel as
drawing commands. Pointer targets and
keyboard routing are projections of the same live session.

Use a private pipe per session. Keep the physical desktop separate by default.
Recording, replay history, plans, routines, scheduling and application knowledge
belong to the optional user program. None belong to the display server.
Separate Linux accounts provide separate file permissions. Two sessions under
the same account still share that account's authority.

## Local controls

The three views describe the same session. A client can request them in either
native or virtual mode. Each request is a new observation. Focus or layout can
change between replies.

| Owner | Responsibility |
|---|---|
| [Blood widgets](../src/native.blood) | Emit role, bounds and relevant state as they draw. For example, one boolean drives both a checkmark and its checked flag. A disabled native button is visible but accepts no click. |
| Application | Supply labels, current data, allowed commands and the meaning of a selection. Choose which values to disclose. Custom drawings need explicit bindings. |
| Session | Attach the current window, generation and frame, translate to screen coordinates, validate input and report pointer capture and keyboard focus. |
| Controller | Choose goals, refresh stale observations and verify outcomes. Keep any history and automation outside the session. |

The GUI list describes the focused window. The mouse view adds titlebar and
resize targets. The keyboard view reports the current destination and shell
shortcuts. Neither input view is a recording or a complete list of application
key bindings. A control name can change with its label. The protocol does not
yet carry a persistent application item key across reordering.

Run the [local checks](../tests/control_test.sh) on the Pi as an ordinary user
from the session directory containing the diagnostic tools. Supply paths to
the binary and app table. The checks open all 27 apps in both test modes
without acquiring the physical display.

```sh
RBD_HOST="$PWD/bin/arm64/rbd-host" bash tests/control_test.sh bin/arm64/rbd-session platform/apps.h
```

## Implementation order

1. Add an opt-in virtual session with explicit, versioned window snapshots.
   Keep pixels off this channel. Fail closed on unsupported drawings.
2. Redraw using only the endpoint's Blood rasterizer and pinned assets. Compare
   against independent native frames and exercise malformed input.
3. Attach bounded semantic state to the same commit as the drawing. Keep input
   addressed to the server's current window generation and frame.
4. Measure real windows. Use [the optional remote adapter](REMOTE.md) for continuous replay and drawing deltas.

## Private endpoint protocol

Launch one Linux ARM64 `rbd-session --virtual` per user session with a private
working directory, a mode 0700 `notes` directory and the normal five tools.
Use dedicated stdin and stdout pipes. No listener or display device is needed.
The application processes belong to the server. An independent `rbd-view`
built by `./verify.sh` uses only Blood's standard I/O capability. Feed it
one binary payload, close input, and use its complete RGBA8 output only if it
exits successfully. Both ends need matching font and icon atlases.

Send one line at a time. Read through asynchronous launch, frame and close
events to the requested response. Consume each announced binary length exactly
before returning to line parsing. A controller must keep draining the pipe.
The operator can still use the original plain `tree` and `tray tree` commands.

| Request | Response |
|---|---|
| `open DeskCalc` | Raise or start the application. Wait for its commit before inspecting it. |
| `snapshot` | The complete workspace if available, an optional focused UI tree from the same dispatch and a final `end`. Virtual only. |
| `ui tree` | One JSON object for the focused client with window number, generation, frame and controls. Each control has an ID, name, role, screen bounds in x, y, width, height order, enabled and click flags. Selected, checked and value appear when applicable. |
| `mouse tree` | Pointer position, capture target, window chrome and an optional one-use drag ticket. Read through `end`. |
| `keyboard tree` | Current route and shell shortcuts through `end`. No key history. |
| `click 4.2 7` | Activate the named control on the matching focused frame. The version here is an example. |
| `type 4.3 text 123` | Queue text against a virtual window version. The same prefix accepts `key enter`. Refresh the tree to confirm the result. |
| `scene` | `scene rbv1 window generation.epoch x y width height bytes` then one client drawing. |
| `scene 4.3` | Same header, zero payload if the requested drawing is still current. Move the cached client area to the new coordinates. |
| `screen` | `screen rbs1 bytes` followed by the active workspace at 1280 × 800, including wallpaper, decorations and Deskbar. Draw the pointer locally. |

Treat `refused` as an unavailable observation or action. Refresh before retrying.
A frame token is local to one connection. Flush caches on disconnect. Control
ID 0 identifies the native content area. Named controls use their current unique
name, including positional row names. Reinspect sorted or filtered lists before
selection. Coordinates can change independently of the application epoch.
The command channel itself has full user authority. Versions prevent stale
interaction and confer no permissions.

## Drawing and limits

[The recorder](../src/drawing.blood) stores clipped fills, gradients, rounded
rectangles, text runs, atlas icons, Q8 lines and discs, ring sectors, skies and
shadows. Each RBV1 record has a 35-byte fixed part and bounded variable data.
RBS1 wraps a shell drawing with one length-prefixed RBV1 per client slot in
stack order. Only the shell can insert slots. The [decoder](../src/view_main.blood)
bounds dimensions, coordinates, payloads, slot count and raster work. Limits
are 128 KiB per drawing and 1 MiB per workspace. Validation failure produces
no output. Virtual composition allocates neither a desktop-sized wallpaper
raster nor a desktop-sized composition raster on the server. The existing
sealed transfer buffers and server window allocations still exist.

Use trusted endpoints for the **whole private session**. Drawing lists include
text and may include occluded or clipped content. Inspection exposes the
calculator value, while document and terminal values stay out of its JSON.
A workspace snapshot is unsuitable for selective support sharing. Raw photo
and video surfaces are unsupported in drawing lists. Virtual sessions disable
speaker playback and screen capture. [Remote sessions](REMOTE.md) add separate
media streams, a persistent local viewer, pinned SSH and opt-in input.
The local pipe still supports one-shot requests. Only the remote launcher
enables change notifications. The adapter compares full snapshots and sends
drawing differences across the remote connection. The endpoint redraws the
complete workspace locally.

Qt and GTK fixtures publish toggle state over the client ABI. Their graphics
still use local toolkit raster buffers. First-party web pages can expose named
text and fields using [web-controls.js](web-controls.js). Its coordinates are
relative to the web viewport. No browser-wide inspection is installed.

## Reproduce the comparisons

On a disposable Linux session directory with the ARM64 executable and tools,
run the capture as an unprivileged user. Install the [ARM64 host adapter](PI.md#usb-desktop-trial) beside `rbd-session`. Run the last two commands on the endpoint with its native adapter. Copy only the test stream to the
endpoint over an existing authorized private channel. The capture harness opts
the reference headless process into test pixel export and forwards only hashes
of those pixels. Its second process sends actual drawing lists.

```sh
RBD_HOST="$PWD/rbd-host" bash tests/view_test.sh --capture ./rbd-session platform/apps.h > views.test
bash tests/view_test.sh --check ./bin/rbd-view < views.test
bash tests/view_test.sh --gate ./bin/rbd-view
```

The test stream can contain real window contents. Keep it private. Live metrics,
calendar time and storage availability can change between independent runs.
[Session results](../RESULTS-SESSION.txt) distinguish live and fixed-input checks.

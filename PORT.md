# Desktop integration ledger

This tracks the original [design](DESIGN.md#desktop-goals) against the physical [Pi session](platform/PI.md#usb-desktop-trial). [Olo](https://olo-desktop.com/) inspired the interface and named controls. The Pi uses direct DRM/KMS. Its clients are separate instances of the same Blood executable. The server owns the monitor and routes input. The USB control channel is for a trusted operator.

[Current HDMI capture](platform/pi-session.png) · [Physical measurements](RESULTS-SESSION.txt) · [Repeatable client test](tests/session_test.py)

## What the Rust port missed

I compared the local `rustbox-desktop` tree at `84dfd33`, including its working tree, with the Blood paths below. The Rust dispatch table in `applets/desk/src/main.rs` and `DisplayServer::managed_applet_geometry` in `applets/display/src/lib.rs` agree on 24 application families. Aliases count once. The presence of a launch path says nothing about feature completeness.

The important link is `spawn_and_register_managed_applet` in `applets/display/src/daemon.rs` and `run_window_client` in `applets/desk/src/apps.rs`. The display owner creates a window, oversees the process, authenticates its connection and receives commits. The original Blood [gallery](src/live24.blood) listed the names while [the launch model](src/desk.blood) changed focus. [The new session](src/session.blood) connects the window manager to [process supervision](platform/hdmi.c) and the existing [private scene protocol](platform/client-abi/rbd_scene.c).

### Application inventory

The session hosts Deskbar and the switch palette. Each of the other 22 families launches a private process. Four start by default. [Window management](src/session.blood), [panel events](src/panels.blood), [documents and Tracker](src/documents.blood), [system views](src/utilities.blood) and [accessories](src/accessories.blood) share the same event protocol. Four [additional views](src/extra.blood) and [Updates](src/settings.blood) bring the total to 27. All 27 ran together on the Pi at the headless test geometry. Large surfaces still share the 24 MiB scene limit. This table distinguishes tested slices from remaining product work.

| Rust entry | Available now | Remaining work |
|---|---|---|
| deskbar | Fold to a workspace summary, six named tray controls, live graphs, date and clock shortcuts, four workspace previews, tab transfer and app restore | Multiple instances, keyboard traversal of the bar and configurable docking |
| agent-screens | AgentScreens uses three private DeskCalc states with named buttons and a screen switch | Attach independent CLI grants, human takeover and arbitrary applications |
| deskcalc | Theme-aware keypad, exact decimal and rational arithmetic, Up recall, named keys and division errors | Longer history, clipboard and richer error reporting |
| preferences | Day and Night previews, saved choice and optional [device controls](platform/SERVICES.md) | More contrast settings, scaling and per-client density |
| activity | CPU, RAM and USB history, live and paused readings, thermal status, memory breakdown, load averages and a link to Tasks | Per-core CPU, pressure data where available and GPU counters |
| tracker | Six read-only places, selectable rows, type labels, page controls and case-insensitive filtering and global sorting before paging | General directory grants, stable snapshots, long names and file actions |
| terminal | One PTY per diagnostic, five pinned ARM64 rboxb tools, bounded transcript and Up recall | More tools by grant, interactive PTY, resize and scrollback |
| palette | F1, type to filter, prefix ranking, arrows, Enter and number selection | Command actions and configurable shortcuts |
| styled-edit | Private Note.txt, cursor navigation, line and column, one-step Undo and Redo, save, recovery copy and dirty-close refusal | User-selected files, Unicode editing, deeper undo and crash recovery |
| viewer | Load Capture.ppm, zoom and pan | Other sizes, formats, file grants and fit controls |
| screenshot | Explicit focused Enter or USB capture, masks client bodies and saves an exclusive preview | User-selected rectangle and destination, revocable sharing |
| doctor | Inspect private directory, session user and groups, service filter, privileges, clock and swap | End-to-end service probes and recovery actions |
| media | ALSA playback worker, audio-position-driven RGB preview, software gain and stopped-player output selection | General containers, seeking, hot switching and measured lip sync |
| calendar | UTC day, week and month grids, select a date to see its distance from today, month navigation and time source label | Local time zones, appointments and notifications |
| mail / notes | Notes stores a private editable Notes.txt with conflict recovery | Structured messages, mail transport and search |
| power | USB link and available battery capacity on refresh | Hardware change subscription, remaining-time estimates |
| people | A private free-text People.txt address book with conflict recovery | Field validation, search and duplicate handling |
| diff | Compare Note.txt against Notes.txt by byte offset, scroll through differences | Line edits and file selection |
| hexview | Inspect Note.txt in 16-byte rows with offsets | File chooser, paging and large-file seek |
| fontbook | Scale and preview the bundled desktop typeface | Installed font discovery, glyph coverage and fallback |
| clock | UTC system or USB estimate, suspends timer when hidden | Time source validation, local zones and alarms |
| tasks | Filter names and sort a read-only snapshot of the top 127 by PID, RSS, anonymous resident memory or threads | Full paging beyond the snapshot, per-process CPU deltas and stable identity for any future process actions |
| expander | Delegate archive and private file operations to the [optional worker](platform/SERVICES.md#expander) | File selection, progress and cancellation |
| keymap | Save Y/Z swap, repeat suppression, primary button, scroll direction and pointer speed | Full layouts, modifiers, repeat rate and configurable shortcuts |

### Connecting rboxb

The [applet suite](https://github.com/atlury/rboxb/tree/d325aa6dddcc72a26d0cdd660fc145cd110111e8) owns the reusable Blood sources. The native session and SSH adapters take the files named in its [component list](https://github.com/atlury/rboxb/tree/d325aa6dddcc72a26d0cdd660fc145cd110111e8/linux/components.py) at [one pinned revision](platform/rboxb.py). The desktop owns framing of window data, selection, drawing and interaction. Each service retains its existing permissions. No shared daemon or general command runner is needed.

* Tracker and the Tasks reader use the same directory cursor as ls. Tracker accepts only the six displayed locations, filters before sorting, then pages the result. Tasks reads process status using the ps parser. It shows up to 127 rows and never requests arguments or environments.
* Drive Setup and Disk Usage use df's checked block counts. The platform adapter collects the mount records. The renderer distinguishes used, reserved and available space.
* The applet suite supplies the SSH client and server handshake. Desktop and package repositories have separate authenticated identities, channel protocols and access decisions.
* [rboxb-services](platform/SERVICES.md) owns OS workers. The desktop pins the source commit for its cross-build. The network adapter takes its stream deadlines, public key format and authenticated channel from the same CLI revision as the installed applets.
* Terminal still has five fixed programs. Extra ARM64 probes built for tests do not grant the session permission to run them.

| Desktop operation | Reuse or extend | Missing work |
|---|---|---|
| Tasks and Activity | ps -J, free, vmstat, iostat, uptime | Keep live graph sampling on existing descriptors. The ps fields RSS and ANON use KiB. START counts clock ticks since boot. |
| Drive Setup and Disk Usage | lsblk -J, findmnt -J, blkid, df, du | The optional adapter supports UUID mounts and private ext4 images. Physical formatting, repair and cancellable tree accounting remain open. |
| Tracker, documents and archives | stat, find, file, cp, mv, diff, xxd, tar, unzip | Confine each request to approved objects and expose progress, cancellation and recovery. |
| Logs | dmesg, logger, syslogd | The current view records window events only. Add scoped, redacted history with retention limits. |
| Updates | Blood zpk | The optional adapter reviews and commits signed private upgrades, audit and rollback. Repository refresh, managed system activation and restart recovery remain open. |
| Networking and hardware | ip, ss, rfkill, udhcpc, lsusb | Saved profiles, pairing, printing, scanning and temporary USB policy use separately installed providers. Hardware qualification and credential provisioning remain open. |
| Calendar, To-Do, media, window management | Native Blood models and services | Event storage, recurrence, notifications and codecs. Keep rendering, input and real-time audio independent of command execution. |

For future commands, validate bounded results and versions before updating a view. Use a separate broker with fixed executable identities, argument schemas, deadlines and output limits. Never let a renderer construct a shell command. For privileged operations, bind approval to a specific plan and recheck the target before committing.

### Eight engine areas

| Rust engine | Blood path | Pi session use |
|---|---|---|
| audio | [audio](src/audio.blood) | [clip broker](platform/playback.c), separate rbd-audio worker and timing checks |
| font-hvif | [font](src/font.blood), [HVIF](src/hvif.blood), [AA text](src/aa_font.blood) | Shared AA glyphs and kit icons |
| layout | [layout](src/layout.blood) | Work-area clamp and window placement |
| query | [query](src/query.blood), [PMA](src/pma.blood) | Tracker uses byte substring search, no live index |
| raster | [raster](src/raster.blood), [UI](src/ui_desktop.blood) | Shared CPU painters and classic window chrome |
| region | [region](src/region.blood) | Rectangular damage, full repaint on scene changes |
| scene | [scene](src/scene.blood) | RBD2 has its own bounded control list. Richer trees run separately |
| theme | [theme](src/theme.blood) | Classic chrome and selectable wallpaper, fixed density |

## BeOS goals on the Pi

| Pattern | Evidence and remaining gap |
|---|---|
| Window ownership | Each process owns its state, socket and two size-sealed pixel buffers. A stopped editor retained its pixels while the calculator committed. Shared user identity still limits isolation. |
| No global wait | The server consumes one packet per ready window. Page flips return through poll with a deadline. A slow client cannot hold a global lock. CPU composition is still serialized. |
| Input priority | One reader collects USB commands and Linux key and relative mouse reports. Nice values were 0 for input and 1 for drawing. A virtual Linux keyboard and mouse exercised hotplug and removal. Physical validation and real-time scheduling remain open. |
| Sleeping when idle | Blocking reads and poll. The folded bar stops clock and sensor deadlines. The visible tray has a minute deadline, or two seconds for live graphs. The visible Clock updates every second. Activity samples at two-second idle intervals while visible and unpaused. Media follows PCM playback. |
| Damage | Normal title drags restore the obscured area and repaint the moving window. Pending damage accumulates until the next flip. Oversize windows, cache misses and stacking changes use full recomposition. |
| Shared buffers | Synchronous native clients reuse one released transfer slot. Toolkit clients still alternate. Both keep a private server snapshot and double-buffered KMS output. Direct drawing and composition have experimental results in [the session report](RESULTS-SESSION.txt). |
| Independent sound | HDMI PCM stayed running while the Media renderer was stopped for 850 ms. It reached frame 20 in 14 commits using silent input. |
| Compact state | Shared integer vector kit and one executable. The retained wallpaper, window snapshots and scanout pages have a real memory cost. |
| Dormant subsystems | The sensor worker sleeps between requests. Closed clients stay closed until launched. Four clients start with the trial. The other 23 launch on demand. The separate `rbd-audio local` worker opens the ALSA device when Play selects a route. |

## Order of work

1. Keep one display owner per physical session. Qualify attached input hardware, document selection, event overload and per-client recovery. Do not add a second system-wide display service.
2. Use the same versioned window and control contract for native apps, private screens and toolkit clients. Require revocation, takeover and permissions before connecting agents to a physical desktop.
3. Test media timing, buffer ownership, hotplug and GPU recovery under stalls. Keep optional directory, remote assistance, scheduling and device policy services outside the local display path. See [D7](DESIGN.md#d7-enterprise-services-independent-of-vendor-protocols) for the enterprise goals.

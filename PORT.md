# Desktop integration ledger

This tracks the original [design](DESIGN.md#desktop-goals) against the physical [Pi session](platform/PI.md#usb-desktop-trial). [Olo](https://olo-desktop.com/) inspired the interface and named controls. The Pi uses direct DRM/KMS. Its four clients are separate instances of the same Blood executable. The server owns the monitor and routes input. The USB control channel is for a trusted operator.

[Current HDMI capture](platform/pi-session.png) · [Physical measurements](RESULTS-SESSION.txt) · [Repeatable client test](tests/session_test.py)

## What the Rust port missed

I compared the local `rustbox-desktop` tree at `84dfd33`, including its working tree, with the Blood paths below. The Rust dispatch table in `applets/desk/src/main.rs` and `DisplayServer::managed_applet_geometry` in `applets/display/src/lib.rs` agree on 24 application families. Aliases count once. The presence of a launch path says nothing about feature completeness.

The important link is `spawn_and_register_managed_applet` in `applets/display/src/daemon.rs` and `run_window_client` in `applets/desk/src/apps.rs`. The display owner creates a window, oversees the process, authenticates its connection and receives commits. The original Blood [gallery](src/live24.blood) listed the names while [the launch model](src/desk.blood) changed focus. [The new session](src/session.blood) connects the window manager to [process supervision](platform/hdmi.c) and the existing [private scene protocol](platform/client-abi/rbd_scene.c).

### Application inventory

Four clients are live. Deskbar and the palette are functions of the session itself. The other 18 families have no launchable Pi window. The middle column identifies the strongest relevant evidence found in Blood or the platform tests.

| Rust entry | Current evidence | Next acceptance test |
|---|---|---|
| deskbar | Live application list, focus and minimized or closed indicators | Activate rows with a pointer and expose workspace state |
| agent-screens | [Separate CLI](src/olo_main.blood) with private screens | Drive a private app while a human uses HDMI independently |
| deskcalc | Live [rational evaluator](src/deskcalc.blood) and named buttons | Verify keyboard and pointer parity, long inputs and errors |
| preferences | [Theme kit](src/ui_theme_icons.blood) and showcase | Apply, revert and persist changes across clients |
| activity | [Model](src/desk.blood) | Show sampled CPU and memory, sleep when hidden |
| tracker | Live read-only places, filter and scroll | Navigate arbitrary permitted roots, handle renames and page long listings |
| terminal | Live single-command PTYs with five allowed tools | Persistent shell with grants, resize, signals and scrollback |
| palette | Live four-way switch by number | Rank and invoke commands from the actual control tree |
| styled-edit | Live private scratch note, cursor, save and dirty-close guard | Open and save user documents with conflict detection and recovery |
| viewer | [Zoom state](src/apps2.blood) | Open a bounded image and pan it |
| screenshot | Capture rectangle checks, external DRM readback for this report | Request consent, redact private content and save from the UI |
| doctor | Health score function and showcase | Report actual service health and recovery outcomes |
| media | [DSP](src/audio.blood), [independent clock test](platform/alsa_clock.c) | Sustain synchronized audio and video while a client is frozen |
| calendar | [Calendar arithmetic](src/extras.blood) and a fixed preview | Navigate real dates, local time zones and scheduled events |
| mail / notes | Counters in [apps2](src/apps2.blood) | Store, edit and recover messages under a user grant |
| power | Battery and link state model | Subscribe to device changes without polling |
| people | Count model | Persist records, search and resolve duplicates |
| diff | Longest common subsequence function | Compare permitted files and navigate changes |
| hexview | Byte formatting | Page through a large file safely |
| fontbook | [Vector glyphs](src/aa_font.blood) and [font parsing](src/font.blood) | Enumerate and preview installed fonts |
| clock | Epoch conversion | Display and suspend a timed view when hidden |
| tasks | Task list model | Enumerate actual processes and recheck identity before actions |
| expander | Limited tar and cpio header parsing | Bound and validate extraction into a granted directory |
| keymap | Event translation and [VM keyboard input](platform/kms_init.c) | Bind and persist shortcuts across devices and layouts |

### Eight engine areas

| Rust engine | Blood path | Pi session use |
|---|---|---|
| audio | [audio](src/audio.blood) | Separate tests only |
| font-hvif | [font](src/font.blood), [HVIF](src/hvif.blood), [AA text](src/aa_font.blood) | Shared AA glyphs and kit icons |
| layout | [layout](src/layout.blood) | Work-area clamp and window placement |
| query | [query](src/query.blood), [PMA](src/pma.blood) | Tracker uses byte substring search, no live index |
| raster | [raster](src/raster.blood), [UI](src/ui_desktop.blood) | Shared CPU painters and classic window chrome |
| region | [region](src/region.blood) | Rectangular damage, full repaint on scene changes |
| scene | [scene](src/scene.blood) | RBD2 has its own bounded control list. Richer trees run separately |
| theme | [theme](src/theme.blood) | Classic theme, fixed density |

## BeOS goals on the Pi

| Pattern | Evidence and remaining gap |
|---|---|
| Window ownership | Each process owns its state, socket and two size-sealed pixel buffers. A stopped editor retained its pixels while the calculator committed. Shared user identity still limits isolation. |
| No global wait | The server consumes one packet per ready window. Page flips return through poll with a deadline. A slow client cannot hold a global lock. CPU composition is still serialized. |
| Input priority | A separate USB reader queues complete commands without blocking on rendering. Its nice value was 0, with drawing at 1. Local evdev and real-time scheduling are open. |
| Sleeping when idle | Blocking reads and poll. The hardware report measures an idle minute. No periodic clock is enabled. |
| Damage | Focused content can update independently. Moving, stacking, background commits and coalesced frames can still repaint the whole desktop. |
| Shared buffers | Two shared client buffers, a retained copy per window and double-buffered KMS output. Direct scanout and GPU composition remain open. |
| Independent sound | HDMI PCM timing was checked separately. No live media playback integration. |
| Compact state | Shared integer vector kit and one executable. The retained wallpaper, window snapshots and scanout pages have a real memory cost. |
| Dormant subsystems | Closed clients stay closed until launched. All four clients start with the trial. Start only requested apps in a general session. |

## Order of work

1. Keep one display owner per physical session. Finish physical input, pointer routing, resizing, document safety and per-client recovery before growing the launcher. Do not add a second system-wide display service.
2. Use the same versioned window and control contract for native apps, private screens and toolkit clients. Require revocation, takeover and permissions before connecting agents to a physical desktop.
3. Test media timing, buffer ownership, hotplug and GPU recovery under stalls. Keep optional directory, remote assistance, scheduling and device policy services outside the local display path. See [D7](DESIGN.md#d7-enterprise-services-independent-of-vendor-protocols) for the enterprise goals.

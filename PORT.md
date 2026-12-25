# Desktop integration ledger

This tracks the original [design](DESIGN.md#desktop-goals) against the physical [Pi session](platform/PI.md#usb-desktop-trial). [Olo](https://olo-desktop.com/) inspired the interface and named controls. The Pi uses direct DRM/KMS. Its clients are separate instances of the same Blood executable. The server owns the monitor and routes input. The USB control channel is for a trusted operator.

[Current HDMI capture](platform/pi-session.png) · [Physical measurements](RESULTS-SESSION.txt) · [Repeatable client test](tests/session_test.py)

## What the Rust port missed

I compared the local `rustbox-desktop` tree at `84dfd33`, including its working tree, with the Blood paths below. The Rust dispatch table in `applets/desk/src/main.rs` and `DisplayServer::managed_applet_geometry` in `applets/display/src/lib.rs` agree on 24 application families. Aliases count once. The presence of a launch path says nothing about feature completeness.

The important link is `spawn_and_register_managed_applet` in `applets/display/src/daemon.rs` and `run_window_client` in `applets/desk/src/apps.rs`. The display owner creates a window, oversees the process, authenticates its connection and receives commits. The original Blood [gallery](src/live24.blood) listed the names while [the launch model](src/desk.blood) changed focus. [The new session](src/session.blood) connects the window manager to [process supervision](platform/hdmi.c) and the existing [private scene protocol](platform/client-abi/rbd_scene.c).

### Application inventory

The session hosts Deskbar and the switch palette. Each of the other 22 families launches a private process. Four start by default. [Window management](src/session.blood), [system and document views](src/utilities.blood) and [accessories](src/accessories.blood) share the same event protocol. The Pi opened all 22 simultaneously. This table distinguishes tested slices from remaining product work.

| Rust entry | Available now | Remaining work |
|---|---|---|
| deskbar | All 22 rows, launch, raise and restore by pointer or name | Workspaces, multiple instances and keyboard traversal |
| agent-screens | AgentScreens uses three private DeskCalc states with named buttons and a screen switch | Attach independent CLI grants, human takeover and arbitrary applications |
| deskcalc | Rational expressions, pointer, keys and named actions | History, clipboard and broader error reporting |
| preferences | Two persisted desktop wallpaper settings | Apply and roll back complete client themes and density |
| activity | Refreshable kernel load averages, memory, tasks and uptime | CPU deltas, history and event subscription |
| tracker | Read-only preset places, 64-entry listing, filter and scroll | General permitted directories, changes and paging |
| terminal | One PTY per approved diagnostic, five fixed host programs | Port those rboxb commands to AArch64, then grants, interactive PTY, resize and scrollback |
| palette | F1, number selection for the first nine windows, clickable list | Search and rank live commands |
| styled-edit | Private Note.txt, cursor, save, recovery copy and dirty-close refusal | User-selected files, Unicode editing and crash recovery |
| viewer | Load Capture.ppm, zoom and pan | Other sizes, formats, file grants and fit controls |
| screenshot | Explicit focused Enter or USB capture, masks client bodies and saves an exclusive preview | User-selected rectangle and destination, revocable sharing |
| doctor | Inspect private directory, service identity, privileges, clock and swap | End-to-end service probes and recovery actions |
| media | ALSA playback worker, audio-position-driven RGB preview, skip stale frames after a pause | General containers, seeking, device changes and measured lip sync |
| calendar | UTC month grid with navigation and system date warning | Time zones, appointments and notifications |
| mail / notes | Notes stores a private editable Notes.txt document | Structured messages, mail transport and search |
| power | USB link and available battery capacity on refresh | Hardware change subscription, remaining-time estimates |
| people | A private free-text People.txt address book | Field validation, search and duplicate handling |
| diff | Compare Note.txt against Notes.txt by byte offset, scroll through differences | Line edits and file selection |
| hexview | Inspect Note.txt in 16-byte rows with offsets | File chooser, paging and large-file seek |
| fontbook | Scale and preview the bundled desktop typeface | Installed font discovery, glyph coverage and fallback |
| clock | UTC display, warns about uninitialized time, suspends timer when rolled up or minimized | Time source validation, zones and alarms |
| tasks | Refreshable PID and command list with paging | Stable identity checks for process actions |
| expander | Check a bounded single-file ustar archive, save to an exclusive fixed name | Multiple entries, compressed input and transaction recovery |
| keymap | Save QWERTY or a Y/Z swap for the physical keyboard | Full layouts, modifiers, repeat policy and configurable shortcuts |

### Eight engine areas

| Rust engine | Blood path | Pi session use |
|---|---|---|
| audio | [audio](src/audio.blood) | [PCM playback worker](platform/playback.c) and separate timing checks |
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
| Sleeping when idle | Blocking reads and poll. The four-client desktop accumulated zero CPU ticks over one idle minute. Only an open visible Clock or active media stream needs timed updates. |
| Damage | Focused content can update independently. Moving, stacking, background commits and coalesced frames can still repaint the whole desktop. |
| Shared buffers | Two shared client buffers, a retained copy per window and double-buffered KMS output. Direct scanout and GPU composition remain open. |
| Independent sound | HDMI PCM stayed running while the Media renderer was stopped for 850 ms. It reached frame 20 in 14 commits using silent input. |
| Compact state | Shared integer vector kit and one executable. The retained wallpaper, window snapshots and scanout pages have a real memory cost. |
| Dormant subsystems | Closed clients stay closed until launched. Four clients start with the trial. The other 18 launch on demand. The ALSA library is linked at startup, the PCM opens on Play. |

## Order of work

1. Keep one display owner per physical session. Qualify attached input hardware, document selection, event overload and per-client recovery. Do not add a second system-wide display service.
2. Use the same versioned window and control contract for native apps, private screens and toolkit clients. Require revocation, takeover and permissions before connecting agents to a physical desktop.
3. Test media timing, buffer ownership, hotplug and GPU recovery under stalls. Keep optional directory, remote assistance, scheduling and device policy services outside the local display path. See [D7](DESIGN.md#d7-enterprise-services-independent-of-vendor-protocols) for the enterprise goals.

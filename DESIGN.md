# rboxb-desktop engineering plan

## Desktop goals

This is the implementation contract for the GUI. The original B0–B5 design and sources follow for historical context. [Verification reports](RESULTS.txt) demonstrate specific checks. A drawing, a model and a running application provide different evidence. Keep a goal open until the behavior works in the live session.

**First acceptance scenario.** Freeze one client for 80 ms and then indefinitely. Continue editing in another window and playing audio. Operate a third window by name on an isolated screen. Take control locally. Disconnect the frozen client and reuse its resources only after outstanding presentation references retire. Record event, audio and display timestamps and confirm that the idle session returns to sleep.

### D1. One usable desktop

Keep the BeOS tabs, small vector icons, readable typography and Deskbar. Reuse the same layout, stack order, active window, damage and control identities for drawing, hit testing and inspection. Store state once. A snapshot or showcase is a view of that state or an explicitly labelled fixture. The clock, health counts, file listings and terminal output in a working session must come from their services.

Start with StyledEdit, Tracker and Terminal. Verify opening, raising, moving, resizing, snapping, rolling up, minimizing, closing, reopening and moving between displays. Route typing to the visible, focused control or the active modal surface. Keep content intact across focus changes. Test keyboard navigation, high contrast, display scale and hot unplug, Unicode text composition, selection, clipboard permissions and accessible names. A file round trip must preserve the intended bytes and metadata, including when save fails.

### D2. Independent input, windows and sound

* Give each window a bounded mailbox and a single owner for local state. Never hold a desktop lock while calling a client, allocating a surface, doing I/O, waiting for a fence, page flip or release. Publish immutable scene snapshots and continue presenting the last completed buffer of a stalled client.
* Isolate input on a high-priority event thread. Dispatch without waiting for rendering. Coalesce superseded motion, preserve ordering of discrete events and cancel an overloaded interaction explicitly. Record the scheduling class actually granted. Measure the 99th percentile from input receipt to dispatch separately from input to photon. Aim below 1 ms for dispatch on named reference hardware.
* Drive audio from device position and [ALSA timestamps](https://docs.kernel.org/sound/designs/timestamping.html). Start with 240 samples at 48 kHz. Keep the audio path free of allocation, locks and graphics waits. Pace video against presentation timestamps, dropping late video if necessary. Measure underruns, maximum lateness and A/V drift over time, including output-device changes.
* Use [blocking events](https://man7.org/linux/man-pages/man7/epoll.7.html) and the nearest active deadline. Start optional services on demand. After the last use, disarm timers and release unused state. Count wakeups, frame submissions, CPU time and resident bytes during a quiet minute. Expect no periodic desktop work without an active clock, animation, stream or job.

### D3. Process boundaries and failure handling

Separate clients, session authority, display/input and optional services. Give each process the minimum handles and operations it needs. Use peer identity, a session, screen and object identifier, generation and allowed operations at dispatch. Bound counts and bytes for queues, waiters, handles and shared memory. Every pending operation has one owner, an absolute monotonic deadline or explicit lifetime, cancellation and a terminal outcome. Timeout does not imply an operation never executed. Never replay an uncertain side effect.

Disconnect, expiry and revocation must retire waiters and credits exactly once. A late reply cannot affect the next occupant of a slot. Exercise loss of a client before and after commit, an unresponsive renderer, a late release, a full queue and restart backoff. Distinguish process enforcement from Blood effects and from policy models.

### D4. Human and agent control

Expose a shared named control tree for native applications. Publish stable IDs, generation, role, accessible name, supported actions, enabled and visible state, bounds in a declared coordinate space, and explicitly readable values. Keep secret fields and their contents out of inspection, history and logs. Document [role and state semantics](https://www.w3.org/TR/wai-aria-1.2/). Support CLI listing, inspection, event subscription and direct actions by identity. Ambiguous names require disambiguation.

Default agents to their own virtual screen without moving the human pointer or changing physical focus. Physical interaction requires an explicit, revocable local grant. Human takeover cancels pending agent actions. Recheck permission and identity at execution. Verify two same-named buttons, stale generations, disabled controls, hidden windows, a revoked grant and two simultaneous screens. Custom canvases need explicit application actions.

Keep routines, scheduling, model reasoning, history and application-specific plans in the optional user agent. Give it its own session and ordinary user permissions. [Virtual views](platform/VIEWS.md) separate input and inspection from rendering. The older scheduling model remains a test of optional service behavior.

### D5. Graphics and media

Track invalidated regions per surface and output. Include both old and new extents on moves. Use shared CPU buffers first, GPU composition for effects and multiple surfaces, and direct scanout where format, transform, color, visibility, capture policy and an atomic test permit it. Track acquire and release fences per buffer. A submission is not a release. Keep the last valid frame when a candidate fails. See [DMA-BUF](https://docs.kernel.org/driver-api/dma-buf.html) and [KMS](https://docs.kernel.org/gpu/drm-kms.html).

Measure sparse and full redraw, bytes copied, missed refreshes, frame-time percentiles, power, memory, VRR, video decode, independent monitor rates and fullscreen games on real GPUs. Compare with the same hardware and workload. Test display loss, suspend/resume and device reset. VM output establishes functional behavior only.

### D6. Native clients

Keep one versioned application protocol and a narrow C ABI. Build the Blood kit first, then [Qt QPA](https://doc.qt.io/qt-6/qpa.html) for a pinned Qt release, [GTK/GDK](https://docs.gtk.org/gtk4/running.html) compiled with a native backend, SDL, EGL and [Vulkan WSI](https://docs.vulkan.org/spec/latest/chapters/VK_KHR_surface/wsi.html). No X server or Wayland intermediary is required by the design. Test a real application from each toolkit without those services. Cover keyboard focus, pointer, text input, clipboard, resize, scale, accessible controls, presentation feedback, release and disconnect. The C fixture alone does not qualify a toolkit.

### D7. Enterprise services independent of vendor protocols

Preserve durable administrative concepts. A user, group, device, service, resource, policy, grant and audit event each have a stable identity independent of hostnames, paths or vendor identifiers. Use optional adapters at the boundary. No Samba, AD, domain join, legacy directory schema or always-on network service is required for a local desktop. Local operation survives management outages within explicit offline policy.

| Service | Contract and acceptance scenario |
|---|---|
| Directory and single sign-on | Enroll users and devices, manage group membership, delegate administration and issue short-lived scoped sessions. Use the [SCIM resource model](https://www.rfc-editor.org/rfc/rfc7643.html) as a reference. Disable a user, revoke sessions and check that an expired offline grant cannot renew itself. |
| Policy and fleet management | Publish versioned policy with deterministic scope, conflict rules, staged rollout, inventory, health, rollback and a visible effective-policy explanation. Test an interrupted update and an offline device rejoining. |
| Files and workspaces | Share approved roots with per-resource rights, quotas, metadata, offline versions, conflict handling and recovery. Concurrent edits must preserve both versions or produce a visible conflict. |
| Remote assistance | Distinguish view, inspect, drive, clipboard, file transfer and unattended operation. Bind consent to a window or screen and time, show an indicator, offer local stop and redact private surfaces. Send changed regions with bounded queues. A slow peer must not stall local presentation. |
| Collaboration and schedules | Chat, presence, calendar, reminders and scheduled application sessions use separate grants. Define recurrence, time zone, DST, missed runs, duplicate suppression and cancellation. See [iCalendar](https://www.rfc-editor.org/rfc/rfc5545.html). Launch automation on a separate screen by default. Chat messages cannot grant execution. |
| Device management | Apply per-device and per-interface policy through a privileged broker. Use [USB authorization](https://docs.kernel.org/usb/authorization.html) and retain a recovery input path. Test composite devices, hotplug, revoked access and real hardware separately from fixtures. |
| Audit and recovery | Record actor, scope, decision, policy version and outcome without typed text or private content. Bound retention. Restore workspaces after a crash without repeating external actions. Verify access to recovery controls when central services are unavailable. |

**Authority.** A local session authority resolves groups and intersects the request with the current policy, delegated scope and local consent. An explicit denial wins. Missing or expired authority denies the managed operation. Keep the actor distinct from the delegating administrator. Each audit record carries stable identities, policy revision, decision reason and an operation ID across retries. View-only support cannot transfer files, elevate itself or read a password field.

**Lifecycle test.** Enroll two devices, add a person to a team, share a project and schedule an application on its agent screen. Disconnect one device, remove the person and transfer the files to a successor. Connected sessions lose access as soon as they apply the change. The disconnected device retains only previously issued offline rights until their fixed expiry. A restart or clock rollback cannot extend them. Reconnect, reconcile both file versions, revoke queued jobs, explain each denial and confirm unrelated local work survived. Repeat with a revoked device, failed policy update and unavailable directory.

The [Blood schedule table](src/enterprise_rt.blood) checks subject, device, screen, application set, revision, grant identity, expiry and revocation. The [revocation set](src/auth.blood) uses a Bloom filter for misses and compares exact grant IDs on hits. It holds up to 64 distinct IDs. At capacity the issuer must handle a failed insertion, for example by advancing the minimum key epoch before discarding old entries. A scope change clears the table. Coalesce missed work by default. Explicit catch-up counts at most eight occurrences per job per wake and preserves phase.

The [local adapter](platform/schedule.sh) persists one-shot private DeskCalc starts. Its trusted caller owns the directory descriptor, binary directory, grant and time. The fixed record stores the initial grant, job, deadline, latest observed time, state and a corruption checksum. Use a unique job ID in that directory and retain the record. A nonblocking lock on a stable sibling file admits one dispatcher per job. The writer syncs a complete staging record, publishes it exclusively for creation or by atomic replacement for updates, then syncs the directory. Blood decides whether to deny, wait or claim. Sync the claim and directory before starting the process. A crash after claiming leaves an uncertain outcome until the authority reconciles it. Never replay it automatically. The adapter confirms the private screen and exits. It provides no arbitrary command launcher, trusted time source, tamper resistance against the directory owner, session hosting or enrollment service.

Require reviewed pure post-quantum authentication and exchange for future remote services. Keep network services disabled until transport policy and independent review allow them. The SSH session cipher exception is scoped to SSH. The [native stream](platform/STREAM.md) treats rendering location as a host grant and a client preference. Allow lossy processing only for explicitly selected pixel workloads. A virtual desktop, a standalone viewport and a viewport with sound use distinct SSH subsystems. A local window reads completed records from a private pipe. Keep identity keys, networking and input forwarding out of the presenter. A first picture can precede playback while the desktop starts. Once playing, use the audio device timeline to choose pictures and skip stale images. A pending buffer release must never block the audio render thread. The [browser prototype](platform/REMOTE.md) is an explicit private-link test with a separate launcher. It starts no system service. Rendering placement is per workload. Keep media local when available, run data-intensive operations near their storage and allow a renderer to supply an independent viewport.

### D8. Release evidence and size control

Use one implementation of each state transition. Prefer replacing duplicate behavior to adding a parallel service. Preserve small standalone builds. Report changes in production source, executables, resident memory and frame cost independently. Keep fixtures outside shipped programs. No new theme, toolkit, service or daemon solely to demonstrate a concept.

For each change, identify the production function, finite domain and negative control where applicable. Check user-visible effects on the real event path. Distinguish deterministic frame comparison, OS integration, measured performance, model proofs and unverified assumptions. Restore the prior snapshot on failed publication. Record platform, toolchain, commands, outcomes and remaining gaps. Do not claim universal progress or zero latency from finite tests.

## Interaction and visual design

The reference is [Olo's desktop gallery](https://github.com/benmyles/olo) and its [workspace pager](https://github.com/benmyles/olo/blob/main/docs/readme/changelog/v2026.12.17/a-workspace-pager-in-deskbar.webp). The [Haiku Deskbar guide](https://i18n.haiku-os.org/userguide/data/export/docs/userguide/en/deskbar.html) describes the compact layout. Our [Blood implementation](src/desktop.blood) draws the landscape, illustrated shortcuts, fold indicator and workspace previews locally. The [Day](platform/pi-session.png) and [Night](platform/pi-night.png) captures show actual application state on the Pi.

* **One way to find an app.** Click the orb or press F1 to open the same searchable list. The 27 entries fit in one column at 1080p. The orb is centered next to the folding control. Test it with first-time users. Ask a new user to find Activity, return to a minimized window and reach Preferences without a keyboard. Measure time to first correct click and unintended actions before adding another launcher.
* **A steady target.** The chevrons keep the outer 40 × 41 pixels in both layouts. A click at the screen edge counts. Folding leaves existing windows in place. Alt+Shift+number offers an alternative to dragging a title tab. [MacKenzie, Sellen and Buxton](https://www.billbuxton.com/fitts91.html) studied pointing and dragging separately. The hit area is a design choice to evaluate on this hardware.
* **Groups that have meaning.** A single header opens search, the tray pairs date and time, the grid shows workspace position, and the running list is scoped to the current desk. A collapsed bar reports which desk and how many apps. [Palmer's common-region experiments](https://www.sciencedirect.com/science/article/pii/001002859290014S) and [Brumby and Zhuang's menu study](https://discovery.ucl.ac.uk/id/eprint/1499240/1/DuncanBrumby_Visual%20Grouping_paper359final.pdf) motivate keeping related controls together.
* **Start with an overview.** Tracker shows places and file types. Filter before limiting the result set. Selection reveals a path. Calendar outlines the selection and shows its distance from today. These decisions follow [Shneiderman's information-seeking model](https://hci.stanford.edu/courses/cs448b/papers/shneiderman96eyes.pdf).
* **Make a reversible action visible.** Preview a theme with the real renderer. Compare edited bytes with the saved baseline after Undo. Retain the last expression and diagnostic for recall. Keep destructive actions outside the diagnostic shortcuts.

The mechanical tests cover hit regions, action routing, saved state and input delivery. They cannot establish legibility, preference or task speed. Check the corner hit, drag, search and recovery tasks on a physical keyboard and mouse at 800 × 600 and 1920 × 1080. Record errors, time and user feedback before tuning the targets.

### Status tray

In [Olo's dark desktop](https://raw.githubusercontent.com/benmyles/olo/main/website/assets/img/desktop-dark-1920.webp) a shallow strip sits between the clock and the CPU, network and memory rows. The [tray code](https://github.com/benmyles/olo/blob/7ee47461d8146b72353efa8342deb86f8baed008/apps/deskbar/src/main.rs#L4400-L4414) puts configurable measurements first. The [status controls](https://github.com/benmyles/olo/blob/7ee47461d8146b72353efa8342deb86f8baed008/apps/deskbar/src/main.rs#L4683-L4895) include performance supervision, Ethernet, notifications, stay-awake and an indicator for automatic approvals. A mark alone cannot establish which sensor a user selected.

The [Pi tray](src/tray.blood) uses six stable targets below the date. Blood shares the same rectangles across hit testing, pointer hints, keyboard focus and named inspection. The bell follows the notice flag on a committed client frame. It can return to an editor on another workspace without reading or displaying document contents. The key opens the read-only Doctor report. Automatic approvals stay outside the desktop.

[Sensor reads](platform/metrics.h) run on a worker with one outstanding request. The display thread waits on its normal event queue. Tray sampling starts at one sample a minute and speeds up to every two seconds when graphs are visible. Changing visibility or rate invalidates older replies. Folding, searching and dimming cancel the sampling deadline. Only hardware measurements, no window content, enter the history.

[Session checks](tests/session_test.sh) cover all six names, keyboard focus, hidden actions and cross-workspace alerts. The [Linux event test](tests/tray_test.c) forces an idle deadline, checks pixel dimming and first input delivery, and queues an old sensor response across a visibility change. Blood checks sample deltas, unavailable data and each target's corners and exclusions at compile time. [Physical evidence](RESULTS-SESSION.txt) and [usage](platform/PI.md#status-tray) cover the remaining hardware assumptions.

### A shared visual language

[Olo's app gallery](https://olo-desktop.com/#apps) and its [Activity screenshot](https://olo-desktop.com/assets/img/app-activity-light-1x.webp) show how a fixed menu, a narrow navigation strip and aligned columns leave room for data. The Pi [live session](platform/gallery/README.md) uses Noto text masks and licensed Olo icon rasters. Paint labels and compute hit targets with the same advances and weights. Reserve 21 pixels for the tab and four pixels for the frame. A reference 840 × 479 panel with its tab is 840 × 500. The process view adds 40 pixels of width and 20 of height. At 1080p reserve the shortcut column in the startup layout. Keep the view readable at smaller sizes by dropping secondary columns before reducing text size.

[DeskCalc](src/deskcalc.blood) parses decimal atoms into checked integer ratios. The session displays a terminating decimal when both the scale and signed digits fit, otherwise a reduced fraction. The keyboard, pointer and tree use the same actions. Up recalls the expression. The [session](src/session.blood) keeps a window update local whenever no higher window or shadow intersects it, even with focus elsewhere.

### Explain resource use

[Activity and Tasks](src/activity.blood) distinguish live samples, paused views and snapshots. Read only preopened, fixed counter files in the Activity service. Keep process enumeration in the separate Tasks service. The link between them requires a current user action. Tasks reads per-process status without requesting arguments or environments. Sorting and filtering operate locally on the retained snapshot. Clients wait at most four seconds per service receive. The display owner never waits on a file read for these views.

The Deskbar and Activity use the same [kernel counters](platform/counters.h) and [history calculations](src/tray.blood). Each has its own sample times. Missing sensors and invalid deltas have a distinct unavailable state. Sampling gaps longer than ten seconds reset the chart. Memory in use equals MemTotal less MemAvailable. The [kernel documentation](https://docs.kernel.org/filesystems/proc.html) explains cache reclaim and how proportional set size distributes shared pages. Measure the whole session using PSS from smaps_rollup. Summing the RSS column in Tasks would double-count shared surfaces. Kernel allocations and scanout also consume RAM outside the process totals.

## Blood and rboxb transition

Ship the native desktop, its libraries and its verification rules in Blood. Use the kernel ABI for device and filesystem operations. Keep every temporary C or foreign-library dependency visible in build and runtime evidence. Release sizes include the adapters. Track external runtime dependencies separately. Qt and GTK are optional client compatibility tests. They stay outside the required desktop runtime.

1. [Cross-build](platform/diagnostics.sh) the five standalone rboxb diagnostics for Linux ARM64. The trial verifies the manifest at launch. Terminal opens an approved executable by descriptor and reports a missing tool even when the host has a command of the same name. Preserve the ABI and refusal tests on toolchain changes.
2. Move document, event, control-packet and PCM validation into Blood with bounded effects. Keep the existing tests at each boundary. Replace the remaining syscall shims one interface at a time, preserving descriptor lifetimes and seccomp restrictions.
3. Replace KMS and audio library calls with checked native interfaces. Compare frame contents, flip completion, device timestamps and silent stall tests on the same board. Require a clean dependency report before claiming a Blood-only runtime. Keep the original display service available for recovery throughout the USB trial.

## Integration status

[Port inventory and BeOS acceptance criteria](PORT.md) tracks each Rust application entry, engine and live hardware result. The physical session uses one unprivileged display owner per seat. It runs the Blood window manager, grants one private socket and buffer pair per client and owns KMS. There is no system-wide application listener. A separate privileged helper should be added only for an operation that requires it, with explicit device and lifetime restrictions. Keep standalone agent screens independent of physical input and display authority.

| Goal | Evidence in this tree | Remaining acceptance test |
|---|---|---|
| D1 | [USB trial](src/session.blood) supports 27 clients, a folding Deskbar, four workspaces and a searchable palette. Private documents survived unmount and remount. | Qualify real keyboard and pointer hotplug, arbitrary document grants, clipboard and recovery. |
| D2 | [Input](platform/input.c) and [PCM](platform/playback.c) have separate execution paths. Click, drag, snap and resize share the USB controller. HDMI audio advanced during a paused renderer. | Measure physical input latency and end-to-end lip sync under contention. Qualify missed wakeups and device changes. |
| D3 | [Filtered panels](platform/panel.c) receive anonymous buffers, private IPC and fixed per-role services. Local sessions use 19 [filtered brokers](platform/policy.h). Eight clients run without a panel broker. The Media broker sends PCM to a separate ALSA worker. Tests cover process loss, stale actions, private saves and failed publication. | Isolate service credentials, exercise hostile load and revocation, add crash backoff and resource accounting. |
| D4 | [Agent tests](tests/olo_test.sh) isolate console authority. The [private session](tests/view_test.sh) exposes UI, mouse and keyboard views and versioned actions. A separate Blood endpoint replays committed client and workspace drawings. | Complete stable item identities across list reordering and web accessibility. Integrate private-screen grants, human takeover and actions already sent. |
| D5 | [VM checks](platform/build-qemu-kms.sh) cover two outputs and unplug. [Vulkan scaling](platform/vulkan_scale.c) matches the scalar reference on VideoCore IV. | The Pi reuses pages on flip events and can update focused content. Complete occlusion-aware damage, GPU reset and direct scanout. |
| D6 | [Qt QPA and GTK snapshot](platform/toolkits) render, receive a hit and submit changed pixels through the headless session in Linux. | Supply real native toolkit windows on ARM64, GDK, SDL, input methods, clipboard, resizing and presentation feedback. |
| D7 | [Recovery tests](tests/schedule_test.sh) exercise a real private start, abrupt exit, clock rollback, expiry, revocation and replay suppression. | Implement the directory, offline policy, transfer, reconciliation and audit lifecycle above. |
| D8 | [Verification](build.sh) fingerprints source, platform adapters, proofs and reference frames. The build compares saved images. | Make publication atomic across the full set and test recovery. |

The [two-panel scene](platform/client-abi/rbd_scene.c) is separate from the live KMS session. It uses private sequenced packets. A release frees the client buffer after a server-owned copy. It says nothing about scanout completion. The client can still write its own mapped pixels. A malicious client can spoil its own image. Validate permissions outside the untrusted control tree. The next step is to host both panels inside the live session and revoke an agent interaction before a paused client resumes.

## Original design

Written before the first implementation. Redo the strongest scientific, first-principles architecture of [rustbox-desktop](../rustbox-desktop) (`61,508` LoC across 15 Rust crates) in **Blood**, using the compile-time refinement, effect-isolation, linear-ownership, and negative-control methodology established in [rboxb](../rboxb). See [PATTERNS.md](PATTERNS.md) for the full catalog of carried-over patterns and excluded anti-patterns.

Neither `rboxb` nor `rustbox-desktop` is modified by this repository.

---

## 1. What we keep vs. what we cut

`rustbox-desktop` grew from an `~18.5K` LoC design into `61,508` LoC of Rust and 36 wave-numbered Lean files. `rboxb-desktop` keeps the durable algorithms and cuts the sprawl.

### Keep (high-value, literature-backed core)

| Engine / Component | `rustbox-desktop` LoC (Rust) | Literature Basis | What Blood Adds |
|---|---:|---|---|
| `theme` | 1,204 | Ottosson Oklab (2020) in `Q18` fixed-point; Warren `icbrt_u64` (*Hacker's Delight* §11-3); IEC 61966-2-1 `SRGB_LIN_U24` and 4,096-byte inverse index with exact midpoint rounding; 16-step monotone WCAG 2.1 contrast bisection; Olo/BeOS `2 px` metrics | Pure zero-cap module; compile-time `Verified` check that every theme/mode pair meets `>= 4.5:1` UI, `>= 7.0:1` terminal, `>= 3.0:1` marks and neutral-grey `a == b == 0` |
| `region` | 906 | Steinhart (1987); Scheifler & Gettys canonical YX-banded regions (ACM TOG 1986); opaque-interior clipping & swapchain damage union | Compile-time `Verified` check of canonical invariants (sorted, coalesced, idempotent, algebraic laws over bounded grids) |
| `layout` | 1,110 | Knuth Box-and-Glue (1984); Balinski-Young cumulative-remainder allotment (1982); `Q4` HiDPI (`1×..2×`); Deskbar work-area clamping | Compile-time `Verified` check that `sum(share_i) == delta`, quota error `< 1 px`, and clamping is bounded + idempotent |
| `scene` | 1,409 | Pointer-free 32-byte pre-order `ControlNode` arena (`subtree_len` pruning); Shamos-Hoey 1D sweep; deterministic `olo-screen` selector resolution | Compile-time `Verified` check of pre-order bounds, occlusion reporting (`under=...`), and ambiguity refusal |
| `wire` | 2,198 | Lamport SPSC ring (IEEE TSE 1977); Ståhl anti-TOCTOU shadow copy; Kung-Morris 1-frame credit (1995); Nitpicker screen isolation (ACSAC 2005); `Take Control` mutex | Injectable transport/clock effects; compile-time finite-state checks for ring bounds, credit conservation, and human-control mutual exclusion |
| `font-hvif` | 5,138 (trim → ~2.0K) | Wang / AFD integer Bézier flattening (1985/1987); Jylänki RLE Skyline bounded atlas (2010); Haiku `HVIF` vector icons; RFC 2083 deterministic PNG encoder | Pure bounded memory; byte-deterministic golden PNG frames in `Classic` & `BeOS R5` Light/Dark |
| `raster` | 2,547 (trim → ~1.4K) | Rob Pike `BitBlt` (ACM TOG 1983); Blinn branchless `div255` Porter-Duff (1994); linear-light glyph blending; `Q15 erf` analytic shadows; BeOS 6-line bevel & glossy yellow tab | Compile-time check of `div255`, alpha monotonicity, and clip-rect containment |
| `query` | 2,050 (trim → ~1.0K) | Packed Memory Array / B-tree + 64-bit trigram Bloom + Crochemore-Perrin Two-Way exact matching (JACM 1991) | Compile-time check of exact matching & Bloom no-false-negative invariant |
| `kit` & `desk` apps | 19,501 (trim → ~4.5K) | Per-window `Looper` + `ControlNode` emitter; `olo-screen` CLI; `Deskbar`; `Agent Screens`; Pratt `DeskCalc` (exact rational + Stein binary GCD); Williams 14-state VT500 `Terminal`; `Preferences`; `Activity`; `Tracker` | Minimal `caps` and `ffi.symbols` per binary; pure logic separated from OS adapters |
| `display` (compositor) | 13,922 (trim → ~2.5K) | Screen `0` physical + Screen `1..N` lazy virtual Agent Screens; Jacobson-Karels integer EWMA pacing; Varghese-Lauck 64-slot timing wheel; tab roll-up/stacking | Injectable surface, clock, and input services; headless rendering works without any OS GPU driver |

### Cut / Defer (keep out of core budget)

- **Cut** the 36 wave-numbered Lean log files — replace with a small, clean set of invariant proofs (`RegionAlgebra`, `LayoutAllotment`, `ColorContrast`, `FrameCredit`, `RingProtocol`, `PreorderArena`) that map 1-to-1 to actual Blood modules.
- **Cut** `audio` (1,394 LoC), `sdk/qt6-qpa`, `BFS`/`ext4` filesystem drivers, `virtio-net`/network protocols, `QMP`, and `Vulkan` until the core desktop, `olo-screen`, and golden frames are complete and verified.
- **Cut** redundant theme presets initially — start with the canonical 2×2 (`Classic` Light/Dark, `BeOS R5` Light/Dark) and add extra palettes only as pure data rows once the solver is verified.
- **Defer** enterprise SSO and file sharing to separate, optional post-B5 Blood daemon packages (`rbd-auth`, `rbd-share`) with isolated `caps` and `ffi.symbols` allowlists — replacing legacy AD/Kerberos/NTLM/SMB with **Macaroon/Biscuit-style attenuated offline tokens** signed with **FIPS 204 `ML-DSA-65`** (local `Argon2id` unlock, proof-of-possession challenge-response), **FIPS 203 `ML-KEM-768` + AEAD** transport, a minimal **9P-style capability-scoped file protocol** (atomic staging, no unencrypted fallback), and an append-only hash-chained audit log. Never bundled into `rbd-core` or `olo-screen`.
- **Target budget:** **~12,000–16,000 LoC** of clean, formatted Blood (vs. `61,508` LoC Rust).

---

## 2. Platform strategy (honest split)

`rustbox-desktop` targeted Linux (`DRM/KMS`, `evdev`, `memfd`, `epoll`, `inotify`, `seccomp`, `musl`). `rboxb` currently builds and verifies natively on **macOS arm64** with Blood dev `11902ea0`.

Rather than forcing premature OS coupling:

1. **100% pure Blood core (`theme`, `region`, `layout`, `scene`, `font-hvif`, `raster`, `query`, `wire` protocol, `deskcalc`, VT500 automaton)** — zero FFI, zero OS imports, compiles and self-verifies natively on macOS arm64 (and later Linux unchanged).
2. **Headless framebuffer & golden PNG backend first** — `rboxb-display --headless` renders real `Screen 0` and virtual `Screen 1..N` Agent Screens directly to deterministic PNG files and serves the complete `olo-screen` protocol (`start`, `windows`, `tree`, `look`, `click`, `set`, `invoke`, `review`, `give`, `take`).
3. **Thin swappable platform adapters last:**
   - macOS host backend (optional preview window / PTY / clock / `kqueue`)
   - Linux backend (`DRM/KMS` + `evdev` + `memfd` + `epoll` + `inotify` + `seccomp`) once Blood Linux target tooling is wired.

---

## 3. Enforcement in Blood (inherited from `rboxb`)

1. **Zero-only refinement gate:** Every executable references `type Verified = u64 where self == 0` constants evaluated directly on real production functions (`THEME_OK`, `REGION_OK`, `LAYOUT_OK`, `SCENE_OK`, `WIRE_OK`, `RASTER_OK`, ...). A nonzero return is the exact first-failure Case ID and stops compilation.
2. **Mandatory negative controls** in `tests/negative.sh` modify disposable copies. Selected faults must fail both checking and release compilation. Replay must reproduce the specified case number, or a nonzero result for a fault without a fixed number. Both default verifiers include the stream and session groups.
3. **Explicit effects & linear ownership:** Pure engines declare empty `needs` (no host services). Owned descriptors/buffers use linear handles + `defer`. Injectable `Host*` / `Probe*` layers run identical decision logic in model checks and production.
4. **Minimal per-binary capabilities:** Every binary ships as its own isolated package (`package.blood`) with explicit `caps` and `ffi.symbols` allowlist. Pure CLI/render tools get zero process-spawn imports.
5. **Honest evidence claims:** Finite exhaustive Blood checks prove only their declared bounds. Abstract Lean 4 / TLA+ models do not prove machine-code refinement. Golden PNG hashes prove determinism, not hardware GPU correctness or universal race/deadlock freedom.

---

## 4. Initial build order (`B0` → `B5`)

| Phase | Scope | Gate |
|---|---|---|
| **B0** | **Pure math core:** `check.blood`, `theme.blood`, `region.blood`, `layout.blood`, `scene.blood` + `build.sh` + `verify.sh` + `tests/negative.sh` | Zero-violation compile-time `Verified` constants for all 4 engines + every mutation rejected at `check+build` with exact Case ID replay |
| **B1** | **Deterministic graphics:** `raster.blood` + `font.blood` (incl. minimal RFC 2083 PNG encoder) | Byte-deterministic BeOS/Olo golden PNG frames (`Classic` & `BeOS R5`, Light & Dark, `1×/1.25×/1.5×/2×`, zero 1-px seams) |
| **B2** | **Protocol & flow control:** `wire.blood` + `display.blood` (headless Screen `0` + virtual Agent Screens `1..N`) | 1-credit conservation, anti-TOCTOU copy, `Take Control` mutex checks + headless `olo-screen` tree/look/click/set/invoke/review transcripts |
| **B3** | **Core utility engines:** `deskcalc.blood` (Pratt + exact rational + Stein GCD), `vt500.blood` (14-state total automaton), `query.blood` (Two-Way + Bloom + bounded index) | Exhaustive finite model gates + differential oracle tests against `rustbox-desktop` cases |
| **B4** | **Desktop apps (`desk.blood`):** `Deskbar`, `Agent Screens`, `Preferences`, `Activity`, `Tracker`, `Terminal` | Driven end-to-end strictly through `olo-screen` selectors + golden PNG verification |
| **B5** | **Lean 4 / TLA+ alignment & OS adapter:** focused `proofs/` checking core theorems + thin macOS preview / Linux KMS adapter layer | Clean `lean -DwarningAsError=true` + TLC pass + native host tests |

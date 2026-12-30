# rboxb-desktop

A BeOS-inspired desktop and private agent screens built in Blood. The interactive desktop, agent screens and Linux client adapter are working prototypes at different stages of integration. [DESIGN.md](DESIGN.md#integration-status) tracks evidence and the remaining acceptance tests.

The [Pass 16 qualification](QUALIFICATION-PASS16.md) records the current three-repository release candidate, VM and AArch64 guest gates, and the Zero 2 W trial.

The core uses integer rendering and standalone executables with limited Blood effects. Optional platform code connects to AppKit, Linux input, shared memory and DRM/KMS. Local operation has no dependency on an enterprise directory, Samba or AD.

## Local control

Each session exposes three [views of its current state](platform/VIEWS.md#local-controls). Use `ui tree` to inspect a focused window, `mouse tree` for pointer and window geometry, and `keyboard tree` for input routing and shortcuts. The same native controls draw and report their interaction state. The caller owns any routines or history.

## Client-side drawing

[Private virtual sessions](platform/VIEWS.md) can send a complete workspace or a focused window as Blood drawing commands. The endpoint redraws locally with the same fonts and icons. A matching window version lets the controller reuse a drawing after a move. The [Pi and Mac comparison](RESULTS-SESSION.txt) measures the payload and checks output pixels.

[Native Blood streaming](platform/STREAM.md) lets a server retain drawings or authorize endpoint rendering up to 3840 × 2160. Exact transfer, adaptive pixel compression and optional client-side 2× reconstruction share one frame protocol. A separate opt-in mode connects a private virtual session to named input. [Native windows](platform/STREAM.md#native-presentation-windows) display the result on Apple silicon and the Pi desktop. Both modes support [opt-in stereo audio](platform/STREAM.md#picture-and-sound). A private interactive session can mix two app pipes. The desktop never starts recording sound.

**Deferred work** includes client-side NPU acceleration, independent cryptographic review and cloud GPU benchmarking. The optional 2× filter currently runs on the client CPU. No NPU is required.

The earlier [browser prototype](platform/REMOTE.md) adds an optional, mutually pinned SSH connection between two trusted machines. The endpoint runs a persistent Blood viewer and shows the desktop in a local browser. It can play local files, receive an audio and video clip, or display a viewport from a remote renderer. This is an experimental private-link path. Local desktops and boot settings are unchanged.

## Live Pi session

The [USB trial](platform/PI.md#usb-desktop-trial) runs one display owner with 27 launchable clients, Deskbar and the switch palette. Tracker, StyledEdit, Terminal and DeskCalc open initially. The other 23 start on demand. [PORT.md](PORT.md) lists exactly what each app can do and the work left. Boot stays unchanged.

Click the **orb** to browse the launcher. Use the top-right chevrons or **F2** to fold Deskbar. **F1** searches all 27 apps. Drag a window's yellow tab onto any of the four workspace previews. The date opens Calendar and the time opens Clock. Preferences previews Day and Night using the same drawing code as the live desktop.

Drag a title tab to move a window live. The [named mouse controls](platform/PI.md#named-pointer-controls) also let a trusted local operator inspect and move the focused window while leaving the human pointer in place.

The [status tray](platform/PI.md#status-tray) works by mouse, keyboard and USB. Press **F3** and use the arrows to explore the six controls. The gauge toggles live graphs, and the bell returns to apps that need attention.

Open **Activity** for live CPU, USB and memory history. Choose **Memory** to see available RAM, completely free pages and cache. **Processes** opens the sortable Tasks list. DeskCalc accepts decimals and keeps results exact, including fractions.

[Native screenshots and artwork credits](platform/gallery/README.md) include the 27-client session's new storage and log views. **Drive Setup** and **Disk Usage** show live mount data on refresh. **Logs** shows recent desktop events. **To-Do** remains a visual preview.

[Optional desktop services](platform/SERVICES.md) connect **Updates** to signed zpk reviews, confirmation, auditing and whole-tree rollback in a private installation. **Preferences → Devices** handles saved network profiles, Bluetooth, USB policy, printers and scanners. **Drive Setup → Manage** handles UUID mounts and private ext4 images. **Expander** calls the standalone tar and ZIP tools. [rboxb-services](https://github.com/atlury/rboxb-services) supplies the optional seat launcher, PCM worker and device operations. The USB trial leaves network, file and device operations off. Media uses a separately installed PCM worker. Experimental file encryption needs a second explicit grant. Keymap and Media have their own input and playback controls.

![Day on the Pi at 1920 × 1080 with Tracker, Calendar, Terminal and DeskCalc](platform/pi-session.png)

[Night](platform/pi-night.png) · [Activity and Tasks](platform/pi-activity.png) · [How to read memory](platform/PI.md#reading-activity-and-tasks) · [Physical tests](RESULTS-SESSION.txt) · [Design references](DESIGN.md#interaction-and-visual-design)

[Shared Blood code](PORT.md#connecting-rboxb) supplies directory enumeration, process status, disk accounting and SSH authentication. The desktop uses a [pinned applet source revision](platform/revisions.sh) at build time. The independent PQC models remain in verification targets.

Terminal runs five standalone ARM64 [rboxb](https://github.com/atlury/rboxb) tools. Click a command or press Up to recall it. The target is an all-Blood desktop. The session links Linux C adapters, libc and libdrm. The separate [rbd-audio worker](platform/SERVICES.md) handles ALSA playback. The VM demo, gallery, toolkit tests and private agent screens run separately.

The optional [VC4 game window](platform/VC4.md) supports focused keyboard and relative mouse input. Click inside the window or press F12 to capture, and press F12 to release. Trusted Pi sessions can use a zero-copy hardware overlay. The standard USB launcher remains unchanged.

## Try the desktop

After building with the toolchain below, try a window transition, inspect a private screen or run the dual-output VM check.

```sh
printf 'wmstate\nalttab\nkey X\nwmstate\nquit\n' | bin/rbd-desk --live-repl
printf 'tree 1\nset 1 7+5=\nwindows\n' | bin/olo-screen --agent-repl
bash platform/build-qemu-kms.sh
```

The VM uses Ctrl+P or F1 for the palette, Escape to dismiss it, Alt+Tab to switch windows and F12 to disconnect the second display. Keyboard input covers lowercase letters, space, backspace and tab. The live renderer sends a frame on request. The `damage` request returns `idle` for unchanged content or `rgba` followed by 640 × 400 × 4 bytes. Both headers end with a newline.

Use `olo-screen --repl` only from a trusted local console. Local commands `key S BUTTON` and `xy S X Y` require human control of screen S. In the macOS window, Take Control moves keyboard input to screen 1, a successful click selects a human-controlled screen, and Give Agent returns the keyboard to screen 0. The [Unix socket adapter](platform/olo_daemon.sh) uses `--agent-repl`. Run `bash platform/olo_daemon.sh serve bin/olo-screen` and pass the printed socket path to `bash platform/olo_daemon.sh send PATH tree 1`. The private directory must belong to this user. Clients on this socket share screen 1. One request can execute at a time. Concurrent callers may receive `err busy`. Stop the adapter locally with Ctrl+C.

## Physical Pi and direct toolkit checks

The [Pi Zero 2 W report](RESULTS-PI.txt) records the Cortex-A53 binaries, offscreen GPU checks and silent HDMI clock test. Follow the [hardware runbook](platform/PI.md) for the board build and USB workflow. The headless checks leave the active desktop alone. The optional USB trial takes over HDMI until the trial ends.

On Linux with Qt 6.4.2 development and private headers, GTK 4 and libdrm development files, CMake and pkg-config, run the two independent clients in both panel positions. The same build exercises the session dispatcher, input translation and file publication.

```sh
work=$(mktemp -d)
cmake -S platform/toolkits -B "$work"
cmake --build "$work"
ctest --test-dir "$work" --output-on-failure
```

The [Qt plugin](platform/toolkits/qt.cpp) hosts one fixed-size raster button on a private socket. The [GTK client](platform/toolkits/gtk_panel.c) renders a [GtkSnapshot](https://docs.gtk.org/gtk4/class.Snapshot.html) using GSK and Cairo. It has no GDK window backend. Each client runs independently of the other, with X11 and Wayland unavailable during the test.

## Documents

- [Desktop goals and acceptance scenarios](DESIGN.md#desktop-goals) cover the live desktop, native toolkit support, independent input and audio, per-window authority and optional enterprise services. The original B0–B5 milestones describe foundations. Integrated applications, full toolkit backends and physical hardware qualification remain open.

- [PATTERNS.md](PATTERNS.md) — Concrete, code-verified catalog of good patterns carried over from `rboxb` and `rustbox-desktop` (plus anti-patterns left behind).
- [DESIGN.md](DESIGN.md) — Architecture, literature matrix, keep/cut table, Blood enforcement model, platform split, and phased build order (`B0` → `B5`).

## Toolchain

For qualification, put Bash 5 first on `PATH` so failed compound assertions stop the test run, including after acquiring the build lock. The build and test entry points use Bash 3.2 or newer, `sha256sum` and GNU `timeout` or `gtimeout`. The [source map](tests/COVERAGE.md) lists the commands and their Blood helpers. Keep `rboxb` and `rboxb-services` beside this checkout for integrated builds. The [source loader](platform/rboxb.sh) reads the [pinned revisions](platform/revisions.sh) from their local Git object stores.

All builds require Blood dev [`903c6ac5`](https://github.com/anomalyco/blood/commit/903c6ac5fe7e87ba199204ebc7547fa9962ae059). The [toolchain check](toolchain.sh) checks the compiler and all files in its standard store against pinned SHA-256 digests. The store must contain no symbolic links. On macOS it reads `~/Library/Caches/rboxb/blood-903c6ac5fe7e87ba199204ebc7547fa9962ae059`. Linux uses the matching directory under `/cache` on the read-only `rbd-linux-blood` volume.

The [host adapter](platform/host.sh) supplies process, descriptor, socket and binary I/O for the platform scripts. With the checked compiler on `PATH`, run `bash platform/host.sh bin/rbd-host` on the build host or `bash platform/host.sh bin/arm64/rbd-host --pi` in the [Pi build environment](platform/PI.md#build). Set `RBD_HOST` to the absolute path of the matching executable on each machine. In a source checkout the scripts use `bin/rbd-host` by default and build it if absent.

## Linux `x86_64` VM Verification (`./verify-linux.sh`)

The verifier runs inside Ubuntu 24.04 Linux `6.8.0-117-generic x86_64` on the Colima `rboxv` profile. [verify-linux.sh](verify-linux.sh) selects the local Clang 18 image by SHA-256. The Linux and QEMU scripts mount the `rbd-linux-blood` volume read-only. Set `RBD_BLOOD_CACHE` to a Docker-visible absolute directory containing `blood-<revision>` to use a read-only host cache. [RESULTS-LINUX.txt](RESULTS-LINUX.txt) records the compiler and executable hashes.

Both default verifiers test the direct and service-backed presenters. They also require the compiler to reject the [stream, session and player mutations](tests/negative.sh) in both check and release builds. Each case must replay the expected failure number.

- [Linux header checks](tests/linux_abi_check.sh) verify 30 constants and 12 KMS layouts against the build headers.
- **Real Linux kernel `seccomp` BPF enforcement (`tests/linux_seccomp_live.sh`):** allowed syscalls wrote `OK` (`exit 0`); forbidden `getpid` was killed by the kernel with `SIGSYS (31)`.
- [Linux results](RESULTS-LINUX.txt) record sizes and hashes of the ten standalone executables and the tests run against them. All seven reference images matched macOS. The [ARM64 report](RESULTS-SESSION.txt) lists the session build and its pinned services. The [December 27 report](https://github.com/atlury/rboxb-desktop/blob/adfd81a9a2446b9038a924c3517c4eb1fefae0d4/RESULTS-LINUX.txt) retains the earlier four-build renderer experiment and the prior QEMU log.
- **Two-process `AF_UNIX` PQC wire exchange (`tests/pqc_ipc_test.sh`):** separate server & client OS processes perform FIPS 203 `ML-KEM-768` handshake (`ek=1184B`, `ct=1088B`, `ss=32B`, streaming `SHAKE-128` `SampleNTT`), FIPS 204 `ML-DSA-65`-signed `SsoToken` verification (`sig=3309B`), `"RBP2"` v2 transcript-bound (`H(ek || ct)`) separate `k_enc`/`k_mac` streaming `SHAKE-256` framing, and live replay/tamper/permission rejection (`rbp2_v2=ok`).
- **Live Blood Linux kernel harness (`tests/linux_live.blood` → `rbd-linux-live`):** `memfd_create` + `F_ADD_SEALS` (`EPERM` on write after seal), `eventfd` + `epoll_wait`, and `AF_UNIX` `socketpair` `rbd-auth`/`rbd-share` exchange (`memfd_seal=ok epoll_eventfd=ok af_unix_share=ok`).
- **Live Linux `SCM_RIGHTS` + `timerfd` + `signalfd` + `seccomp` harness (`tests/linux_scm_live.c`):** `EINTR`-safe `write_all`/`read_all`/`waitpid_retry`, sealed `memfd` FD passed across forked OS processes via `sendmsg`/`recvmsg` `SCM_RIGHTS` (`EPERM` on write after seal), `timerfd_create`/`timerfd_settime` expiry, `signalfd` `SIGUSR1` receipt, and forked kernel `seccomp-bpf` killing forbidden `SYS_getpid` (`scm_rights_memfd=ok timerfd=ok signalfd=ok seccomp_sigsys=31`).
- **Isolated Blood multi-client display daemon (`tests/rbd_daemon_live.blood` → `rbd-daemon-live`):** drives pure Blood `daemon_core.blood` against real Linux `epoll`, 2 `AF_UNIX` client sockets, sealed `memfd`, cross-client hijack denial, parked waiter wakeup, disconnect pruning, and child reincarnation circuit breaker (`clients=2 epoll_mux=ok memfd_sealed=ok hijack_denied=ok waiter_woken=ok reincarnate_trip=ok`).
- **Three-process pure Blood desktop IPC (`tests/rbd_mp_peer.blood` + `tests/rbd_mp_desktop_test.sh`):** spawns 3 separate Linux OS processes (`daemon`, `desk-client`, `olo-agent`) over kernel `AF_UNIX` sockets + a shared sealed `memfd` (`F_SEAL_SEAL | F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_WRITE`, `EPERM` independently verified by both `desk-client` and `daemon`), kernel `SO_PEERCRED` peer UID authentication (`getsockopt`), real `32×16` RGBA rendered button surface (`fb_new`/`fb_fill_rect`/`fb_draw_circle`, `crc32_ieee` verified across processes), `epoll` multiplexing, live keyed reorder diff preserving `node_id=101` + `FLAG_UNTRUSTED_LABEL` JSON (`"untrusted":true`) encrypted inside `RBP2` v2, FIPS 203 `ML-KEM-768` + FIPS 204 `ML-DSA-65`-signed `SsoToken`, live refusal of unsealed attach / cross-client hijack / raw XY / stale `tree_epoch`, routed named click (`Save`) → `desk-client` commit epoch `2` → parked waiter woken, and full `dmn_retire_credit`/`dmn_detach_shm`/Nygard `HalfOpen` teardown/recovery (`procs=3 epoll_mux=ok peercred=ok fb_crc=ok memfd_sealed=ok mfd_eperm=ok reorder_diff=ok taint_json=ok mlkem768=ok rbp2_v2=ok mldsa65=ok checks=6/6 half_open=ok named_click=Save frame_epoch=2`).
- **Dynamic `SCM_RIGHTS` double-buffer bridge (`tests/rbd_mp_scm.c`):** passes double-buffered sealed `memfd` pair + `eventfd` release fence dynamically via `sendmsg`/`recvmsg` `SCM_RIGHTS` (zero inherited `memfd`s), verifies tear-free ping-pong swap, and hands a dynamically received sealed-ready `memfd` directly into pure Blood 3-process `rbd-mp-peer` (`dyn_3fd=ok dblbuf_tear_free=ok evfd_release=ok blood_3proc=ok`).
- **WM + REPL + `RBP2` v2 adversarial fuzzing (`tests/wm_and_repl_fuzz.sh`):** deterministic pointer routing, 11 overflow/oversized inputs, 400 randomized property-fuzz steps asserting strict bounds/anchor/`olobounds` invariants, and 4 malformed/truncated/huge-length `RBP2` v2 wire cases (`ptr_routing=ok adv=11/11 prop_steps=400/400 anchor_inv=ok olo_sync=ok rbp2_wire_fuzz=4/4`).
- **Isolated Blood OS `Tracker` FS/xattr/WAL backend (`tests/rbd_tracker_live.blood` → `rbd-tracker-live`):** drives pure Blood `bfs_wal.blood` + `query_ext.blood` against real Linux `open`, `flock(LOCK_EX)`, `fsetxattr`/`fgetxattr`, torn-tail detection, `wal_compact_valid_prefix` + atomic `rename`, `crc32c_castagnoli`, and live on-disk ARIES `wal_v2_replay_atomic` rollback (`flock=ok xattr=audio/wav wal_torn_detected=ok wal_compacted=ok aries_rollback=ok crc32c=ok`).
- **Cross-architecture determinism:** **7/7 golden PNGs are bit-identical** (`sha256` exact match) between **macOS `arm64`** and **Linux `x86_64`**.
- Linux platform fixtures include the following checks.
  - [Input and timer](platform/beos_rt_live.c) records actual overlap during an 80 ms simulated window stall. Timer reads measure scheduling only. See also the [KMS transport test](tests/kms_io.c).
  - **Pillar 2 (`platform/rbd_sandbox_live.c`):** hardened `seccomp` BPF (`O_TMPFILE`/write `openat` + `creat`/`openat2`/`unlink`/`rename`/`truncate` killed with `SIGSYS=31`), `RLIMIT`, `timerfd` deadline via `pidfd_open`+`pidfd_send_signal`, `openat2(RESOLVE_BENEATH | RESOLVE_NO_SYMLINKS | RESOLVE_NO_MAGICLINKS)` probe, real kernel **Landlock LSM enforcement** (ABI `v4`, `landlock_restrict_self` allowing only `/dev/null` and returning `EACCES` on `/etc/hostname` and `/tmp/rbd-ll-denied`), and `SO_PEERCRED` peer UID verification → `SANDBOX LIVE OK: ro_openat_allow=ok wr_openat_sigsys=31 rlimit=ok timerfd_deadline=pidfd openat2=beneath_blocked landlock_abi=4 landlock_enforced=eacces_ok peercred_uid=0`.
  - [Native ABI](platform/client-abi/rbd_client.c) uses a shared memory pair and epoch-tagged eventfd releases. The RBD2 fixture requires a release before the next commit. Timing out leaves ownership unchanged. Both ends must use the same revision.
  - **Pillar 5 (`platform/usb_policy_probe.c`):** deny-by-default USB sysfs policy evaluator → `USB POLICY PROBE OK: approved_kbd=allow mass_storage=deny bad_hid=deny`.
  - **Pillar 6 (`platform/perf_simd_bench.c`):** runtime SIMD dispatch benchmark on `x86_64` including non-temporal streaming stores (`_mm256_stream_si256` per Roofline model) → `PERF SIMD OK: scalar=428Mpx/s swar64=428Mpx/s(exact) avx2=536Mpx/s(exact) avx2_nt=542Mpx/s(exact)`.

## Component models and platform experiments

The desk utility modes `--zlib-dyn` and `--gpos-stdin` accept up to 16 MiB of input, including the 16-byte pair header for GPOS. The share model keeps the last eight mutation IDs for each of eight subjects. A ninth subject requesting a tracked mutation receives a capacity error. Restarting the model clears its history. The share model checks verified subjects against a revocation set before looking up a previous request. Each set holds up to 64 distinct IDs. Insertion reports when the set is full. The schedule model uses grant IDs in its own set.

The showcase and application gallery use fixture data. The Blood policy models below are separate from OS enforcement. See [integration status](DESIGN.md#integration-status) for the live paths.

- **`src/beos_rt.blood` (`BRTK_OK`):** per-window lock slots (`WinLockSlot`), high-prio input ring (`RtInputRing`), independent 48 kHz `AudioClockState` + `av_sync_drift_us`, integer second-order DLL/PI drift servo (`AudioDllState`, Adriaensen 2005), dormant subsystems (`active_subsystems = 0`), blocking `epoll_wait(..., -1)` (`platform/kms_init.c`), and `live_render_fb_cached` idle-skip (`src/live.blood`).
- **`src/sandbox_rt.blood` (`SBOX_OK`):** monotonic privilege derivation (`SandboxSpec`, `NS_ALL = 0x78020000`, `sandbox_can_derive`), `openat2_flags_safe` (`RESOLVE_STRICT_SANDBOX = 0x0e`), `SO_PEERCRED` console-vs-agent `socket_op_allowed`, `DeadlineTable`, and `O(1)` 64-slot hashed timing wheel (`TwWheel`, Varghese & Lauck 1987).
- **`src/olo_live.blood` (`OLOL_OK`):** live dynamic multi-app dual Human + AI control tree broker (`LiveTreeBroker`), opaque persistent `node_ids` keyed reconciliation, `expected_tree_epoch` TOCTOU guard (`OLO_ERR_STALE_EPOCH = 7`), zero-polling `SemanticEvent` diffs, `FLAG_UNTRUSTED_LABEL` taint tagging in `olo_format_node_json_ex`, and console/agent socket separation.
- [Enterprise model](src/enterprise_rt.blood) includes damage tile headers, device policy, chat ordering and scheduled windows. The [enterprise contract](DESIGN.md#d7-enterprise-services-independent-of-vendor-protocols) describes delegated sessions, offline expiry and revocation.
- **`src/perf_rt.blood` (`PERF_OK`):** `classify_scanout_path` (with DRM `format_modifier_ok`, `no_crtc_transform_or_gamma`, `atomic_test_only_ok`), `vrr_frame_budget_ns`, explicit `TimelineFence`, runtime `select_simd_backend` (`AVX-512`/`AVX2`/`NEON`/`SWAR-64`), and incremental Pineda 1988 `28.4` subpixel rasterizer with top-left fill rule (`raster_tri_cov_tl_32`).

- **[showcase-classic.png](platform/showcase-classic.png)** (`rbd-desk --showcase classic`) — BeOS R5 golden tab, layered sky-gold silk wallpaper, Tracker, Preferences (15 themes), Olo Doctor, Terminal, Deskbar (Orb, clock, tray, CPU/Net/Mem bars, W1/W2/W3), Trash.
- **[showcase-tokyo.png](platform/showcase-tokyo.png)** (`rbd-desk --showcase tokyo`) — `ModernBar` dark `— □ ×` chrome, Terminal (`Shell [Blue]` joined tab), Olo Doctor, Tracker `/data`, MediaPlayer (3-tier LED EQ + peak caps + dual-trace Minsky oscilloscope + separated L/R VU meters + tracklist + transport).
- **[showcase-aqua.png](platform/showcase-aqua.png)** (`rbd-desk --showcase aqua`) — glossy `AquaBar` traffic lights + `aqua · Light`.
- **`src/aa_font.blood` (`AAFN_OK`):** 107 proportional mixed-case anti-aliased vector glyphs + UI symbols (`—`, `·`, `«`, `»`, `↑`, `↓`, `×`, `▸`, `▲`, `▼`, `…`, `✓`), optical kerning, bold weight, integer SDF rounded-rect / circle / soft-shadow / capsule-line primitives.
- **`src/ui_theme_icons.blood` (`UIIC_OK`):** all **15 WCAG-verified themes**, all **5 `ChromeStyle`s**, layered wallpaper renderer, and **17 multi-layer shaded outlined vector icons** (including glossy Olo orb and metallic Trash).
- **`src/ui_desktop.blood` (`UIDS_OK`):** reusable widget painters (menu bars, collapsible sidebars, search boxes, segmented tabs, 3D/primary buttons, `▲/▼` scrollbars with grip lines, status bars with live dots + resize grips, Deskbar meters) and `ui_render_showcase`.

- **`src/font_gpos.blood` (`GPOS_OK`):** OpenType `GPOS` v1.0/v1.1 `Coverage` Format 1/2 (rejects inverted `end_g < start_g` ranges), `ClassDef` Format 1/2 (rejects inverted ranges), `PairPos` Format 1/2, `ExtensionPos` (type 9), deduplicated `"kern"` lookup dispatch (`rbd-desk --gpos-stdin` matched real `Arial.ttf`'s 45,346B `GPOS` & `kern` tables 4/4: `AV=-152`, `To=-227`, `Wa=-76`, `VA=-152`).
- **`src/deflate_dyn.blood` (`DDYN_OK`):** end-to-end RFC 1951 `BTYPE=10` dynamic Huffman DEFLATE compressor (Knuth 3-byte hash + depth-4 chain LZ77 with lazy deferral, Larmore & Hirschberg 1990 **Package-Merge** optimal length-limited codes, zero-run RLE `17`/`18`, `HCLEN`, `zlib` framing). The [desk](tests/desk_test.sh) and [parser](tests/parser_fuzz_and_kat.sh) checks decode `rbd-desk --zlib-dyn` with an independent [Blood decoder](tests/oracle). Recorded samples (`repeat64` `64B→44B`, `prose` `540B→65B`, `fib143` `143B→40B`, `big4k` `4096B→113B`, all `BFINAL=1, BTYPE=10`).
- **`src/daemon_core.blood` (`DMN_OK`):** pure Blood multi-client display broker (sealed `SHM` slots, auth/credits, parked epoch waiters, disconnect pruning, sliding-window `5-in-60s` `CrashCircuitBreaker` with monotonic `pidfd_gen`, Nygard `Closed → Open → HalfOpen` cooldown recovery, and Brooker equal-jitter `xorshift64` backoff).
- **`src/audio.blood` (`AUDIO_OK`):** full RIFF/WAVE subchunk `decode_wav_s16_stereo` (mono→stereo upmix & stereo), multi-voice `synthesize_track_chunk` (`rbd-desk --wav-stereo`: `2ch 16-bit 48000Hz 480 frames`, `1964B`, `L != R`), 64-pt Radix-2 FWHT (`analyze_spectrum_fwht`), quarter-wave Q15 sine LUT (`fm_next_sine`), Zavalishin TPT ZDF SVF (`zdf_svf_step`), 4-point Catmull-Rom/Hermite cubic resampler (`resample_hermite_q16`), and radius-stabilized coupled-form oscillator (`CoupledOsc`, `osc_coupled_next`).
- **`src/kit_ext.blood` (`KITX_OK`), `src/query_ext.blood` (`QRYX_OK`), `src/gfx_ext.blood` (`GFXX_OK`), `src/bfs_wal.blood` (`BFS_OK`), `src/linux_abi.blood` (`LINUX_OK`)** — includes `PieceTable` coalescing + `O(1)` undo/redo + `pt_delete`, forward Myers (1986) `O(ND)` edit distance (`<= 128B`), compound `BfsPred` evaluation + `wal_v2_compact` (ARIES + tombstones), `OLOBFSJ1` v2 WAL format (ARIES `WAL_OP_BEGIN`/`WAL_OP_COMMIT` atomic replay + `crc32c_castagnoli`), binary-search `region_contains` + `region_collapse_overflow`, Flexbox §9.7 `glue_solve` + total `mul_div_euclid_i64`, Jylänki Waste Map + `fmix32` atlas, RLE span deltas + guarded `hey_eval_guarded` + cross-screen `clip_read_allowed`, strict RFC 3629 UTF-8 validator + `OSC 52` block, `auth` NUL/backslash rejection + Biscuit `RevocationSet` Bloom/epoch, `share_exec_idempotent` at-most-once cache, IEC 61966-2-1 `blend_over_linear` (reusing `SRGB_LIN_U24`) + `bayer4_dither_u8` + separable `shadow_precompute_1d`, multi-column trapezoid `vec_add_edge` + `vec_add_cubic`, bounding-box CSR tile binning + opaque fast write, `HVIF_STYLE_GRAD_V` + auto-close contours, `rat_approx_cf`, and 4-tier `seccomp` policy (bans `io_uring_setup`, `pidfd_getfd`, `userfaultfd`, `kexec_file_load`, `clone3`, `x32`).

- **`src/deep.blood` (`DEEP_OK`):** RFC 1951 `BTYPE=10` canonical Huffman Kraft/code-length table + streaming `BandStream` (`adler32_combine`), `Q2` subpixel glyph phasing + bold dilation, 8-shape per-app `HVIF` icon library, RFC 4330 `SNTPv4` 48-byte packet codec, and dual-head per-CRTC flip isolation.
- **`src/codec_ext.blood` (`CODEC_OK`):** `adler32_combine`, Horspool lazy-match heuristic, stored lossless PNG encode/decode roundtrip (CRC/Adler checked), 3 gradient **`HVIF` icon packs** (`Classic`, `BeOS`, `Monochrome`), and real SFNT `.ttf` glyph-to-`Framebuffer` hook (`tests/ttf_file_test.sh` verified against `Arial.ttf`, `upm=2048`).
- [Application gallery](src/live24.blood) lists 24 application names and draws selected examples with `rbd-desk --apps24`.
- [Interactive desktop](src/live.blood) shares hit order and paint order. Commands include `pointer`, `alttab`, `drag`, `max`, `min`, `restore`, `resize`, `snap`, `rollup`, `close`, `reopen`, `key`, `palette`, `olobounds` and `wmstate`. See the VM frames [before](platform/qemu-kms-live-before.png) and [after](platform/qemu-kms-live-after.png) opening the palette.
- **`src/audio.blood` (`AUDIO_OK`), `src/compositor.blood` (`COMP_OK`), `src/apps2.blood` (`APPS2_OK`), `src/bfs_wal.blood` (`BFS_OK`).**
- **Full bare-kernel QEMU `x86_64` hardware CI (`platform/kms_ci_init.c`, `platform/full-qemu-ci.sh`):**
  - **Boot #1:** `ext4=ok wav_bytes=1004 setxattr_rc=0 flock=ok inotify=ok`, `eth0=10.0.2.15 http_lo=true dns_slirp_rx=61 sntp_ok=true sntp_utc=1798091400`, `pcmC0D0p=true open=ok`.
  - **Boot #2** checks for `ext4=ok wav_bytes=1004 xattr=audio/wav jnl_bytes=26` after a cold reboot on the same image. The journal contains a 22-byte record and a four-byte CRC.

## Historical macOS arm64 profile

Two passes of zero-behavior-change, **100% bit-exact** optimizations (all 7 golden PNGs + all 3 showcases byte-for-byte identical, and cross-arch `macOS arm64 == Linux x86_64` bit-identical):

- **`src/desk_main.blood` (`run_live_repl`):** wired `live_render_fb_cached` and `png_cache` into `--live-repl` (invalidating on `key`, `palette`, `rollup`, `drag`, `filter`, `tick`, or `redrawn`).
- **`src/raster.blood` (`fb_new`, `fb_put_px`, `fb_fill_rect`, `fb_fill_gradient_v`, `fb_draw_shadow`):** row-buffer `push_bytes` initialization, opaque (`a == 255`) pixel and row-span `slice_mut` fast paths, and wired separable `shadow_precompute_1d` (`W + H` erf evaluations instead of `2 × W × H`) with one private slice or shared pin per clipped shadow row up to 2,048 pixels wide. Wider shadows use constant-alpha runs.
- **`src/font.blood` (`encode_png_rgba`, `deflate_fixed_block_into`, `adler32_update`, `paeth_predictor`):** rolling `<= 64 KB` pre-allocated banded Paeth filter + hoisted `ry==0`/`x<4` specializations + algebraic Paeth, RFC 1950 `NMAX=5552` Adler-32 modulo batching, precomputed `FIXED_LIT_CODE`/`REV5` bit-reversal LUTs, and `band_gen`-tagged `head[4096]` reuse (zeroed once instead of 64× per `1280×800` frame).
- **`src/ui_theme_icons.blood` (`paint_wallpaper`):** precomputed `wy_tab[x]` (eliminates `2 × W × H` per-pixel divisions) and row-hoisted `ra2_y`/`rb2_y` glow skips.
- **`src/aa_font.blood` (`sdf_rrect_q8`, `aa_fill_rrect`, `aa_stroke_rrect`, `aa_draw_shadow`, `aa_line_q8_cov`, `aa_fb_line_q8`, `aa_draw_glyph`):** exact `ox==0`/`oy==0` `isqrt_u64` skip, band-split `aa_fill_rrect` (`<=3` `fb_fill_rect` bands + 4 corners only), border-only `aa_stroke_rrect`, interior-skipping strips in `aa_draw_shadow`, H/V div-free + `max_d2` `isqrt`-skipping capsule lines, and one private slice or shared pin per clipped glyph row.

Measured peak RSS, clock-independent counters (`/usr/bin/time -l`), and REPL throughput (macOS `arm64`):

- `rbd-desk --showcase classic` (`1280×800`, `218 KB` PNG): instructions `1,043.8M → 544.2M` (`-47.9%`), cycles `252.7M → 103.3M` (`-59.1%`, IPC `5.27`), RSS `10.77 → 7.12 MB` (`-33.9%`, footprint `6.50 MB`).
- `rbd-desk --apps24` (all 24 apps + PNG): instructions `200.9M → 111.3M` (`-44.6%`), cycles `46.5M → 21.0M` (`-54.8%`, IPC `5.29`), RSS `3.89 → 3.03 MB` (`-22.1%`, footprint `2.41 MB`).
- `rbd-render classic-light 2x` (`1280×800`, `56,164B` PNG): `332.7M` instructions, `55.9M` cycles (IPC `5.95`), RSS `10.62 → 6.98 MB` (`-34.3%`, footprint `6.52 MB`).
- `rbd-desk --live-repl`: cold `raw1 4.33 ms`, cached `raw2 0.32 ms` (`3,078 FPS`, vs `4.57 ms` / `219 FPS` baseline); cold `png1 4.36 ms` (`29,249B`), cached `png2 0.02 ms` (`49,332 FPS`).

## Verification

The reports below describe the revisions and source hashes recorded in each run. Compare them with the current source and dependency pins before using a report as release evidence.

Run `./verify.sh` for macOS and `./verify-linux.sh` with the local Linux image and compiler volume. The separate QEMU script uses the cached Alpine kernel and modules or provisions them with Docker.

- [macOS report](RESULTS.txt) covers ten binaries, ten Lean files, finite checks and compiler rejection tests. In `proofs/`, run `java -cp /path/to/tla2tools.jar tlc2.TLC FrameCredit` to check [FrameCredit.tla](proofs/FrameCredit.tla) separately. With epochs 0 through 7, TLC generated 4,249 states and found 288 distinct states with no invariant violations. Human submissions have priority. An agent needs control at submission. A later human takeover lets that frame complete. The eventual return of a credit assumes weak fairness of retirement. Neither the model nor the guest runs bound the time a physical device takes to retire a frame.
- [Linux report](RESULTS-LINUX.txt) covers Linux execution and comparison with the seven checked-in reference frames. A reference image change requires deliberate review.
- A model check establishes its declared cases. The tests do not establish unrestricted race freedom, end-to-end security, perfect A/V sync or general toolkit compatibility.

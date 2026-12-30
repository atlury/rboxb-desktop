# Pi Zero 2 W qualification

Use the data USB port and an already authorized Bootstrapo management channel. The board can remain headless. The launcher is site-local. Keep credentials, host pins and device addresses outside this repository. The headless checks require no boot edits, persistent installation, DRM master, keyboard or mouse. The optional USB trial takes over one HDMI output.

## December 28 hardware run

The Zero 2 W Rev 1.0 ran Linux 7.2.11-zero2w-r48 on AArch64 with 4 KiB pages. The staged programs ran under an unprivileged account. Seven golden PNGs, live output and a private agent action passed. Both 1280×800 Vulkan nearest-neighbour comparisons matched exactly. The ALSA clock reported 24,016 played frames in 500,062 µs.

The session exercised all 27 applications with 19 filtered brokers and eight broker-free clients. HDMI PCM continued while the renderer was suspended and reached frame 20 in 13 commits. A separate 18-second foreground trial validated 1920×1080 at 60 Hz and recorded five page flips. The timed trial restored the previous desktop service. Its running state and original bundle checksum were verified before the private trial directory was removed. This was a live trial on the existing installation. Fresh-media installation and unattended endurance were outside this run.

## Build

Put Bash 4 or newer on `PATH`. Start with the verified compiler and reference binaries from `bash verify.sh`. On the build host select the same pinned Blood and standard store. Provide Apple Clang with an AArch64 backend and Docker with a Linux x86-64 builder. Review the [builder recipe](arm64.Dockerfile) and retain the approved image ID. Reuse that ID for repeat links. Rebuilding can change transitive packages.

```sh
unset BLOOD_STD_SNAPSHOT BLOOD_DB
compiler=$(bash toolchain.sh)
export PATH="$compiler:$PATH" BLOOD_STD_STORE="$compiler/std-store"
export BLOOD_TOOLCHAIN=local BLOOD_TOOLCHAIN_AUTO=0 BLOOD_CALLS=off
mkdir -p bin
docker build --iidfile bin/arm64-builder.id - < platform/arm64.Dockerfile
export RBD_BUILD_IMAGE="$(cat bin/arm64-builder.id)"
bash platform/arm64.sh bin/arm64
```

The cross-builder checks Blood packages, removes the ARMv8.2 baseline features from the exported IR, compiles for Cortex-A53, links for 4 KiB pages and runs each program under that CPU model before publishing it. Hardware-specific routines can retain explicitly approved features behind runtime dispatch. It refuses unexpected feature strings. Recheck the ISA and page size on a different target.

Build the three optional checks in a matching ARM64 Linux sysroot with ALSA and Vulkan development files. Use `cc` on the target or configure `CC` for cross-compilation. The interactive session links libdrm. Its optional local playback worker links ALSA. The hardware run used the board's runtime libraries as cross-link inputs and development headers from Ubuntu.

```sh
CC=${CC:-cc}
flags='-mcpu=cortex-a53 -Os -Wall -Wextra -Werror -fPIE -pie -s -Wl,-z,max-page-size=4096,-z,separate-code,-z,now,-z,relro,-z,noexecstack'
$CC $flags platform/vulkan_scale.c -lvulkan -o bin/arm64/scale
$CC $flags platform/alsa_clock.c -lasound -pthread -o bin/arm64/clock
$CC $flags -Iplatform/client-abi platform/client-abi/rbd_client.c platform/client-abi/rbd_scene.c tests/scene_live.c -o bin/arm64/scene
```

## ARM64 diagnostic builds on December 28

The [diagnostic hashes](../RESULTS-ARM64.sha256) cover all 25 commands accepted by [diagnostics.sh](diagnostics.sh) at applet revision `bf55e523c73aee7328538fcc1d9b7ec1946ad559`. The cross-builder image was `sha256:5dc4459b533639bcb5f97cba2645870d6dfb7a92c2ab5bf192d0e4c07e65ad49`. With the environment above and the pinned compiler and image, run the following from the repository root.

```sh
bash platform/diagnostics.sh bin/arm64/diagnostics \
    uname id whoami date uptime chroot tar zip unzip rb-seal ps lsblk findmnt \
    free vmstat iostat lsusb ip ss rfkill ntpdig ssh ssh-keygen gpgv zpk
(cd bin/arm64/diagnostics && sha256sum --check ../../../RESULTS-ARM64.sha256)
```

All 25 passed the ELF and startup checks, including the expected error status with stdout closed under Cortex-A53 emulation. A separate offline ARM64 VM with Linux 6.1.0-59 ran unprivileged checks of the five Terminal commands, memory and process reports, the temporary mount and binary TAR and ZIP round trips. It repeated 64 signed cache collection, rollback and reinstall cycles. The five Terminal executables, chroot and zpk matched their preceding builds byte for byte. The zpk hash matches the separate [physical microSD run](https://github.com/atlury/rboxb/blob/main/zpk/VERIFICATION.md#physical-aarch64-run-on-december-28).

## Run without touching the active display

Stage just the twelve executables in an empty temporary board directory. The launcher accepts an executable basename and arguments, runs the matching file in that directory, preserves binary standard input and output, and returns the program status. Run as an unprivileged user with no new privileges and a 12-second deadline. Only the clock requires access to the audio group. Check that the PCM is idle before opting in. Remove the temporary directory after the test.

```sh
bash tests/board.sh "$LAUNCHER"
bash tests/board.sh "$LAUNCHER" hdmi:CARD=vc4hdmi,DEV=0
```

For the scaler only, select the Bootstrapo ICD with `VK_DRIVER_FILES=/usr/share/vulkan/icd.d/rpi-vk-driver.json`. On the tested driver, `BOOTSTRAPO_VC4_GPU_IMAGE_COPY=1` enabled GPU copies between mapped linear staging images and optimal images. Set it per process. The [Vulkan blit](https://docs.vulkan.org/refpages/latest/refpages/source/vkCmdBlitImage.html) uses nearest sampling between optimal images. The driver did not advertise linear RGBA blits. The test compares the entire output with a scalar expansion on the host.

For timing, alternate the option between 0 and 1 for the same `rbd-desk --live-raw` frame. Time only submission through fence completion with the monotonic clock. Each invocation creates its own resources. These timings exclude creation, pipe I/O, rendering, presentation and USB. A fence completes the copy into host memory. The USB session below checks page flip completion separately.

The [ALSA PCM](https://www.alsa-project.org/alsa-doc/alsa-lib/pcm.html) check writes silence, subtracts queued delay from submitted frames and samples monotonic device status. A separate video consumer pauses for 80 ms. It skips missed 60 Hz ticks when it wakes. The result tests short-term clock progress. It cannot measure sound reaching the listener or light reaching the screen.

## USB desktop trial

The [Blood session](../src/session.blood) uses [Noto and Olo artwork](gallery/README.md) and shared [controls](../src/native.blood) with its own [landscape, shortcuts and Deskbar](../src/desktop.blood). The 27 launchable clients use [RBD2](client-abi/rbd_scene.c) over private packet sockets. The new ARM64 binary is separate from the ten portable targets. The session needs libdrm and libc on the Pi. Local playback also needs the ALSA library for `rbd-audio local`. No X server, Wayland server or network listener is required.

Use the build environment above. Each link and ELF inspection runs as an unprivileged user with no network, a read-only image and private temporary files. The toolchain, target headers and libraries come from that image. The build checks Blood's LLVM declarations against [the C prototypes](session.h) and generates the Blood panel names and IDs from [the shared registry](apps.h). Both builders check for ARM64 PIE, RELRO, immediate binding, a non-executable stack and permitted libraries. They reject embedded library search paths and text relocations.

```sh
mkdir -p bin/arm64
bash platform/session.sh bin/arm64/rbd-session
bash platform/host.sh bin/arm64/rbd-host --pi
bash platform/diagnostics.sh bin/arm64/rboxb
bash platform/diagnostics.sh bin/arm64/private chroot
```

The session, Terminal and remote builds read [the pinned rboxb tree](https://github.com/atlury/rboxb/tree/ea22a83ea53a06ce44c9d2830b0d3b0b236ca1d3) from the adjacent Git repository. Local edits and the currently checked out branch do not affect source selection. The compiler and host tools stay on the build machine. The five Terminal programs are installed separately for the trial.

[diagnostics.sh](diagnostics.sh) probes the target headers, checks the ARM64 utmp layout and uses CLOCK_BOOTTIME for uptime. The build links the pinned CLI Blood stdio callback before the Blood runtime and checks that each tool reports a write error with stdout closed. It requires qemu-aarch64 in the build container. To cross-build additional read-only tools for testing, specify their names and a separate output directory. For example, run `bash platform/diagnostics.sh bin/arm64/probes ps findmnt lsblk`. Test programs outside Terminal are never added to its allowlist.

For the non-display test, copy `rbd-session`, `rbd-host`, the complete sibling `rboxb/` directory, the [session test](../tests/session_test.sh) and [its Bash helpers](../tests/desktop_io.sh) to an empty, trusted directory on the board. Place both scripts beside `rbd-host` and make Bash and GNU `timeout` available. Keep rboxb/ and the five executables root-owned and unwritable by group and others. The Tracker navigation test expects multiple pages in /usr/bin and a single visible match for WHOAMI. The test uses a private temporary note. It exercises all 27 applications and checks 19 filtered brokers, eight clients without brokers and broker exit on shutdown. From that directory run the following as the local operator.

```sh
chpst -u nobody:video setpriv --nnp timeout 80 bash session_test.sh ./rbd-session
chpst -u nobody:video setpriv --nnp timeout 5 ./rbd-session --probe
```

For local playback build the [service binaries](SERVICES.md#installation-and-tests) and install rbd-audio next to rbd-session as a root-owned executable. For the optional sound test check that the HDMI PCM is idle. Use the audio group and add `--pcm` after `./rbd-session` on the session test command. It writes silence on the Pi's vc4hdmi card, uses a temporary clip and suspends only its own Media renderer. Allow at least 4 MiB of temporary storage. The test expects the PCM status under card1.

For the physical trial use an authorized Bootstrapo USB connection. The current desktop will stop, so save any work first. Stage `rbd-session`, the `rboxb/` directory and [pi-trial.sh](pi-trial.sh) as `trial` in `/run/rboxb-hdmi/desktop`. Generate `SHA256SUMS` in the matching trusted host staging directory with `shasum -a 256 rbd-session trial rboxb/{uname,date,id,uptime,whoami} > SHA256SUMS` in Bash or Zsh. On Bootstrapo, BusyBox `chpst` accepts just one group. Stage the pinned `private/chroot` and its parent directory as root with mode 0700, and include `private/chroot` in the same shasum command. The helper keeps `/` as the root and sets the primary and supplementary groups. Terminal cannot launch it. On systems with a multi-group `chpst` the launcher can also run without this helper. It checks the identity, all device groups and `NoNewPrivs` before stopping the desktop. For sound, stage rbd-audio as root with mode 0755 and include it in the same shasum command. The installer must omit it entirely for a silent trial. Transfer the manifest with the files. The directory and parents must be root-owned and unwritable by others. The launcher drops to nobody with video, input and audio groups and no new privileges. Only the launcher and operator manage the old service and private FIFO. The launcher does not edit boot configuration.

```sh
cd /run/rboxb-hdmi/desktop
sha256sum -c SHA256SUMS
setsid sh ./trial view </dev/null >session.log 2>&1 &
```

A board with an unset clock can use an optional UTC estimate for display. Pass the **host's** current integer Unix time in the trial environment as `RBD_USB_UTC` just before launch. The launcher accepts it only when system time is earlier than 2020, then uses boot-relative elapsed time. Calendar and Clock label this estimate. It has transfer delay and clock drift. The Pi system clock, deadlines, file times and Terminal's `date` remain independent. The Deskbar clock wakes for minute changes only while visible.

Use `short` for an 18-second trial. Only short mode accepts a timer exit at or after its deadline as a normal stop. Earlier alarms and unrelated errors propagate. View mode stays active until explicit return, lost USB carrier, a session failure or reboot. The launcher refuses a second mount at the document store. It forwards termination to the trial and retries unmounting and restarting the previous service. Check its exit status and the mount table if recovery fails. If the launcher itself is killed, first stop the trial and use `/sbin/rust-init start mayonnaise-desktop` from the authorized recovery console. On reboot the original enabled service remains selected.

### Document storage

The trial uses a private notes directory below /var/lib/rboxb-desktop. On this Pi the root filesystem had 240 MiB free but zero blocks available to ordinary users. The trial uses an 8 MiB preallocated file named documents.img, owned by root with mode 0600. The launcher mounts it as ext2 at store with nosuid, nodev and noexec, then unmounts it on return. The image persists. There is no boot-time mount or change to root filesystem reservations. The launcher never creates or formats an image.

Note.txt, Notes.txt and People.txt hold up to 4096 printable ASCII or LF bytes each. A service reads private, singly linked regular files, compares the saved baseline under a directory lock, writes a fresh 0600 file and syncs the file and directory. Changed content triggers a conflict. Each editor can save a separate recovery copy without overwriting an earlier one. The names are Recovered.txt, Recovered-Notes.txt and Recovered-People.txt. Use Discard and then confirm to abandon a dirty edit. A failed directory sync is reported separately. The advisory lock coordinates cooperating writers only. Keep backups. USB loss can discard unsaved edits.

Expander requires the [archive worker and grant](SERVICES.md#expander). Screenshot uses Enter while focused and saves a masked 320 × 180 P6 preview as Capture.ppm. Viewer reads that exact format. Neither operation replaces an existing output. Move completed outputs elsewhere before reusing their names.

Media accepts private Clip.wav and Clip.rgb files. Use a canonical 44-byte PCM header with 48 kHz, stereo, signed 16-bit little-endian samples, a whole number of 100 ms intervals and a maximum duration of 30 seconds. Each interval requires one tightly packed 320 × 180 RGB24 frame. Both files must fit the volume. Only Play opens the PCM. Choose HDMI, headphones or default before playing. Louder and Quieter adjust the player in 10% steps. Closing Media stops playback. Minimizing leaves audio active.

### Status tray

Hover over a mark to see its meaning in place of the clock. F3 enters the strip. Use the arrows to move, Enter or Space to activate and Esc to leave. Over USB, use `tray tree` for names, coordinates and hints. F2 folds the bar. Searching or folding hides the controls.

| USB action | What it does |
|---|---|
| `tray temperature` | Open Activity. The number is thermal zone 0 in Celsius. A chip replaces a missing reading. |
| `tray graphs` | Toggle CPU, combined USB network traffic and RAM use. Click a graph for Activity. |
| `tray usb` | Open Power to check USB carrier and battery telemetry where supported. |
| `tray notifications` | Cycle through windows with a pending edit or error, including on another workspace. |
| `tray awake` | Toggle a ten-minute idle dimmer. Input restores the image and the first event is delivered. This only changes pixel brightness. |
| `tray access` | Open Doctor to see user and group IDs, privileges, service filtering, document access, clock and swap. |

The default is awake with graphs off. Preferences for the strip last until exit. Visible sensors update once a minute, or every two seconds with graphs on. The tray suspends sampling when hidden or dimmed. The first rate needs two samples. A dash means the reading is unavailable.

### Reading Activity and Tasks

Open Activity with the temperature mark. **Overview** charts up to 32 samples. CPU counts idle and I/O wait as idle. USB adds receive and transmit rates on `usb0` and scales to the largest visible sample. Live updates use a two-second wait between events. Pause freezes the view. Refresh takes one reading. Minimizing, rolling up or changing workspace suspends updates.

**Memory** shows the kernel estimate of what new applications can use, including reclaimable pages. The meter uses total minus available. Completely free memory excludes pages in use as cache. The rows overlap. See [Linux memory accounting](https://docs.kernel.org/filesystems/proc.html). The time is a display estimate on boards using `RBD_USB_UTC`.

**Processes** opens Tasks, a separate read-only snapshot. Click a numeric header to sort, click again to reverse, type to filter by process name, Esc to clear and use Previous or Next to scroll. RSS counts shared pages in each process. Anon is the anonymous resident portion. The snapshot keeps up to 127 processes with the largest RSS, shows the read count and reports skipped reads. Names use at most 15 printable bytes. Refresh to resample. The Activity menu item returns to the charts.

### Local commands

Use the root-only FIFO from the same directory. Each line contains at most 96 printable ASCII bytes. `tree` reports the focused window's instance, frame, control names and screen-space bounds in `session.log`. This interface has a single trusted operator. It provides no remote grants or independent multi-user permissions.

```sh
timeout 2 sh -c 'printf "open DeskCalc\ntree\n" >private/control'
tail -22 session.log
```

For a line like `window 4 4.2`, send `click 4.2 7` to activate the named button. A tree query can still see the previous frame immediately after input. Wait for the new epoch and inspect the changed state. `sent` means queued. A repeated action with an old frame or old instance is refused. Do not blindly retry a side effect on timeout.

| Command | Behavior |
|---|---|
| `open Tracker`, `open StyledEdit`, `open Terminal`, `open DeskCalc` | Launch or bring forward, restore if minimized |
| `deskbar`, `palette`, `alttab` | Fold the bar, open app search or switch between visible windows. F1 searches all clients. Use letters, arrows, Enter, 1 through 9 or Esc |
| `workspace 2`, `send 2` | Switch to desk 2 or move the focused window there. Alt+1 through 4 switches, Shift+Alt+1 through 4 sends. Drag a title tab onto a workspace preview to send it |
| `open Logs`, `kind`, `pause` | Filter the last 15 session events by type, toggle updates or type a search. The time source is the display clock. |
| `open Disk Usage`, `open Drive Setup`, `row 0`, `refresh` | Choose a mounted volume by zero-based row or by arrow keys. Counts are snapshots. The ring and bar show used, reserved and available space. |
| `open To-Do` | Select rows in a nonpersistent preview. |
| `open Updates` | Review signed private package changes, approve, audit or roll back with the [optional service](SERVICES.md). The standard trial disables these operations. |
| `open Preferences`, `open Drive Setup` | Devices and Manage open the optional controls. Only a trusted local launch can enable the workers. |
| `open Keymap` | Change Y/Z layout, repeat, mouse primary button, wheel direction and pointer speed. |
| `dayview`, `week`, `month`, `earlier`, `later` | Change Calendar view or time range. |
| `day 25`, `refresh` | In Calendar, select a date in the displayed month or return to today. Click the Deskbar date for Calendar or its time for Clock |
| `overview`, `memory`, `pause`, `resume`, `refresh` | Select and control Activity readings |
| `text Term`, `key esc`, `sort 1` | In Tasks, type a filter, clear it or sort by RSS. Columns 0 through 3 are PID, RSS, Anon and Threads. |
| `text 12.5+7.25`, `key enter`, `key up` | DeskCalc computes an exact result and recalls the previous expression |
| `move left`, `move right`, `move up`, `move down`, `rollup`, `min` | Move, roll the tab or minimize |
| `max`, `restore`, `snap l`, `snap r`, `resize DX DY` | Resize with ordered buffer handoff. Snap requires sufficient space for the minimum width |
| `pointer X Y`, `down`, `up`, `cancel` | Absolute pointer and button commands. A normal window follows its title tab. Release commits the move or border resize. Cancel restores the original position. A stationary tab click rolls up. The tab squares close and maximize |
| `mouse tree` | Inspect the pointer and focused window. Returns screen rectangles for Titlebar, Close, Zoom and the lower-right ResizeSE handle when expanded |
| `drag TICKET Titlebar DX DY`, `drag TICKET ResizeSE DX DY` | Move or resize the observed window by signed pixels without moving the user’s pointer. The reply is `moved` or `refused` |
| `key X`, `key space`, `key backspace`, `key enter`, `key esc`, `text TEXT` | Send input to the active app |
| `go /usr`, `refresh`, `key up`, `key down` | Tracker filters six preset places case-insensitively. Select a row with `select 2`, turn pages with `previous` and `next`, clear with Esc |
| `key left`, `key right`, `save` | Move the edit cursor and save. Home, End, Up and Down move between line positions. `undo` alternates undo and redo for the last edit. All three editors accept `recover` |
| `run uname`, `run date`, `run uptime`, `run id`, `run whoami` | Run one approved ARM64 rboxb executable on a PTY. Up recalls the command. The 4 KiB transcript drops prior exchanges when needed and marks oversized output as truncated. No shell expansion |
| `close` | Ask the app to exit. StyledEdit refuses with unsaved changes |
| `stop` | Force the active client to exit. Unsaved edits will be lost |
| `return` | Exit the whole USB session, losing unsaved edits and restoring the previous service |

### Named pointer controls

Request `mouse tree` through the same private FIFO as `tree`. Read through `end`. The mouse row contains X, Y and the captured window ID, with zero for no capture. Each target row contains X, Y, width, height and a stable name. The window manager supplies these rectangles. Use the regular tree for buttons inside a client.

A ready window can return a one-use ticket. Make a single relative drag the next command, within five seconds. For a 48-pixel move left and a 24-pixel move down, substitute the returned ticket in `drag TICKET Titlebar -48 24`. The session checks the focused instance, current frame, pending resize, button state and action. An intervening pointer or keyboard command invalidates the ticket. Close and Zoom are inspection targets only for this command. On refusal or timeout, query the tree again and check the actual result before deciding on another action. Resize completion needs a new committed client frame.

This is the trusted local operator channel. A ticket guards freshness. It grants no access to the FIFO. Keep agents on private screens unless a separate controller mediates physical access, limits actions and can revoke access on human input. Never hand the raw FIFO to an untrusted agent.

Tracker requests at most 64 eligible entries per batch. It skips dotfiles and flags omitted names outside the printable ASCII range or longer than 61 bytes. Tracker sorts the entire filtered result by name before slicing pages. It refuses requests with more than 65,536 eligible rows. The plus sign indicates more entries. A new request rescans the directory, so concurrent changes can repeat or skip rows. Tracker offers read-only selection.

Use open followed by any name from Deskbar. See [the application inventory](../PORT.md#application-inventory). Local keyboard shortcuts include F1, F2 to fold, F3 for the tray, Alt+Tab, Alt+F4, Alt+Left or Right for snap, Alt+Up for maximize, Alt+Down for minimize and Ctrl+S for save. Ctrl+Z toggles the last edit. The evdev reader watches event0 through event15 for keyboards and relative mice. Touch input and independent seats are outside this test.

The input reader and display loop are separate. A full input mailbox applies backpressure to the reader. It never waits directly for a client to finish drawing. The display owner keeps the last completed client image, enforces a five-second startup deadline and waits at most two seconds for a flip event. A stalled app after startup remains visible until recovery or explicit stop. The two-page scanout path updates both generations of damage. Changes while a flip is pending coalesce into a bounding rectangle covering the pending damage.

Renderers have a 32-descriptor limit, a 96 MiB address-space limit and an ARM64 seccomp allowlist. A renderer cannot open paths or execute programs. A private service per applicable role handles fixed file, telemetry, diagnostic or playback requests. In local mode 19 brokers have [syscall filters](policy.h) and the same resource ceilings. Eight clients run without a panel broker. Terminal pins five program descriptors before filtering. Its PTY and loader require extra operations. Media sends PCM from its file reader to the separate [audio worker](SERVICES.md). The display owner has broader authority. Syscall filters do not confine filesystem paths. They share the same Linux identity and supplementary groups. The original test kernel lacks Landlock. Enable Landlock before using the Terminal launcher or Media playback. These measures reduce renderer authority. Hostile workloads, service compromise, same-UID interference and denial of service remain outside the assurance evidence. Use the trial for trusted local applications only. The separate [optional OS workers](SERVICES.md) have different resource limits and rely on the caller’s OS permissions. They are disabled by default.

## Optional VC4 game window

See [VC4.md](VC4.md) for the game-side adapter, loader requirement, session modes and frame ownership. The standard USB script continues to launch the ordinary desktop. The [session results](../RESULTS-SESSION.txt) separate physical measurements from headless tests. The [follow-up review](REVIEW-c12458a.md) records changes to the desktop, services and trial launcher.

## Isolated AArch64 smoke test on Apple silicon

Run `bash tests/arm_guest.sh BIN FIXTURES` with the AArch64 desktop programs and all eight workers in BIN, plus the five Terminal applets in BIN/rboxb. The test uses QEMU with HVF. It boots without networking, shared directories or a persistent disk. It runs the six component checks, compares five golden frames, exercises the worker help entry points and checks the Terminal commands. The physical launcher tests above still cover board devices, sound and graphics.

Supply a trusted uncompressed ARM64 Linux Image named `kernel`, a static `busybox`, and the target libraries `ld-linux-aarch64.so.1`, `libc.so.6`, `libm.so.6`, `libgcc_s.so.1`, `libdrm.so.2` and `libasound.so.2` in FIXTURES. The test logs hashes of the files used. The qualification run used Debian bookworm's linux-image-6.1.0-59-arm64 6.1.195-1 and busybox-static 1.35.0-4+deb12u1+b1, with the libraries from the pinned ARM64 builder. These files are local test dependencies.

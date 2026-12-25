# Pi Zero 2 W qualification

Use the data USB port and an already authorized Bootstrapo management channel. The board can remain headless. The launcher is site-local. Keep credentials, host pins and device addresses outside this repository. The headless checks require no boot edits, persistent installation, DRM master, keyboard or mouse. The optional USB trial takes over one HDMI output.

## Build

Start with the verified compiler and reference binaries from `sh verify.sh`. On the build host select the same pinned Blood and standard store. Provide Apple Clang with an AArch64 backend and a running Linux build container with `gcc-aarch64-linux-gnu`, `libc6-dev-arm64-cross` and `qemu-user`.

```sh
compiler="$HOME/Library/Caches/rboxb/blood-3118b9b4f3b4dc653c4e80c7a56d32129265ff2d"
export PATH="$compiler:$PATH" BLOOD_STD_STORE="$compiler/std-store"
export BLOOD_TOOLCHAIN=local BLOOD_TOOLCHAIN_AUTO=0 BLOOD_CALLS=off
export RBD_BUILD_CONTAINER=your_build_container
python3 -B platform/arm64.py bin/arm64
```

The pinned compiler emitted ARMv8.2 atomics that trapped on Cortex-A53. The helper checks Blood packages, removes the known newer feature attribute in the exported IR, compiles for Cortex-A53, links for 4 KiB pages and runs each program under that CPU model before publishing it. It refuses unexpected feature strings. Recheck the ISA and page size on a different target.

Build the three optional checks in a matching ARM64 Linux sysroot with ALSA and Vulkan development files. Use `cc` on the target or configure `CC` for cross-compilation. Only these checks use the additional device libraries. The hardware run used the board's runtime libraries as cross-link inputs and development headers from Ubuntu.

```sh
CC=${CC:-cc}
flags='-mcpu=cortex-a53 -Os -Wall -Wextra -Werror -fPIE -pie -s -Wl,-z,max-page-size=4096,-z,separate-code,-z,now,-z,relro,-z,noexecstack'
$CC $flags platform/vulkan_scale.c -lvulkan -o bin/arm64/scale
$CC $flags platform/alsa_clock.c -lasound -pthread -o bin/arm64/clock
$CC $flags -Iplatform/client-abi platform/client-abi/rbd_client.c platform/client-abi/rbd_scene.c tests/scene_live.c -o bin/arm64/scene
```

## Run without touching the active display

Stage just the twelve executables in an empty temporary board directory. The launcher accepts an executable basename and arguments, runs the matching file in that directory, preserves binary standard input and output, and returns the program status. Run as an unprivileged user with no new privileges and a 12-second deadline. Only the clock requires access to the audio group. Check that the PCM is idle before opting in. Remove the temporary directory after the test.

```sh
python3 -B tests/board.py "$LAUNCHER"
python3 -B tests/board.py "$LAUNCHER" hdmi:CARD=vc4hdmi,DEV=0
```

For the scaler only, select the Bootstrapo ICD with `VK_DRIVER_FILES=/usr/share/vulkan/icd.d/rpi-vk-driver.json`. On the tested driver, `BOOTSTRAPO_VC4_GPU_IMAGE_COPY=1` enabled GPU copies between mapped linear staging images and optimal images. Set it per process. The [Vulkan blit](https://docs.vulkan.org/refpages/latest/refpages/source/vkCmdBlitImage.html) uses nearest sampling between optimal images. The driver did not advertise linear RGBA blits. The test compares the entire output with a scalar expansion on the host.

For timing, alternate the option between 0 and 1 for the same `rbd-desk --live-raw` frame. Time only submission through fence completion with the monotonic clock. Each invocation creates its own resources. These timings exclude creation, pipe I/O, rendering, presentation and USB. A fence completes the copy into host memory. The USB session below checks page flip completion separately.

The [ALSA PCM](https://www.alsa-project.org/alsa-doc/alsa-lib/pcm.html) check writes silence, subtracts queued delay from submitted frames and samples monotonic device status. A separate video consumer pauses for 80 ms. It skips missed 60 Hz ticks when it wakes. The result tests short-term clock progress. It cannot measure sound reaching the listener or light reaching the screen.

## USB desktop trial

The [Blood session](../src/session.blood) uses the same vector type, wallpaper, window and widget painters as the classic showcase. The four real client processes use [RBD2](client-abi/rbd_scene.c) over private packet sockets. The new ARM64 binary is separate from the nine portable targets. The Pi supplies libdrm and libc. No X server, Wayland server or network listener is required.

Use the build environment above. In the disposable cross-build container, install the libdrm headers, expose `xf86drm.h` and `xf86drmMode.h` in `/tmp/pi`, keep `drm.h` and companions in `/usr/include/libdrm` and provide the target's trusted ARM64 `libdrm.so.2` as `/tmp/libdrm.so`. The build checks the emitted LLVM parameter lists against the declared C ABI, then cross-links for the A53.

```sh
mkdir -p bin/arm64
python3 -B platform/session.py bin/arm64/rbd-session
```

For the non-display test, copy the executable and [session test](../tests/session_test.py) to an empty, trusted directory on the board. The test uses a private temporary note. From that directory run the following as the local operator.

```sh
chpst -u nobody:video setpriv --nnp timeout 40 python3 -IBu session_test.py ./rbd-session
chpst -u nobody:video setpriv --nnp timeout 5 ./rbd-session --probe
```

For the physical trial use an authorized Bootstrapo USB connection. The current desktop will stop, so save any work first. Stage `rbd-session`, [pi-trial.sh](pi-trial.sh) as `trial` and a trusted host-generated `SHA256SUMS` covering both files in `/run/rboxb-hdmi/desktop`. The directory and parents must be root-owned and unwritable by others. The session runs as `nobody:video` with no new privileges. Only the launcher and operator manage the old service and private FIFO. The launcher does not edit boot configuration.

```sh
cd /run/rboxb-hdmi/desktop
sha256sum -c SHA256SUMS
setsid sh ./trial view </dev/null >session.log 2>&1 &
```

Use `short` instead of `view` for an 18-second trial. View mode stays active until explicit return, lost USB carrier, a session failure or reboot. The normal exit handler requests the previous service. If the launcher itself is killed, first stop the trial and use `/sbin/rust-init start mayonnaise-desktop` from the authorized recovery console. On reboot the original enabled service remains selected.

### Local commands

Use the root-only FIFO from the same directory. Each line contains at most 96 printable ASCII bytes. `tree` reports the focused window's instance, frame, control names and screen-space bounds in `session.log`. This interface has a single trusted operator. It provides no remote grants or independent multi-user permissions.

```sh
timeout 2 sh -c 'printf "open DeskCalc\ntree\n" >private/control'
tail -22 session.log
```

For a line like `window 4 4.2`, send `click 4.2 7` to activate the named button. Fetch the new tree after a commit. `sent` means queued. A repeated action with an old frame or old instance is refused. Do not blindly retry a side effect on timeout.

| Command | Behavior |
|---|---|
| `open Tracker`, `open StyledEdit`, `open Terminal`, `open DeskCalc` | Launch or bring forward, restore if minimized |
| `alttab`, `palette` and `key 1` through `key 4` | Switch windows. Escape dismisses the palette |
| `move left`, `move right`, `move up`, `move down`, `rollup`, `min` | Move, roll the tab or minimize |
| `key X`, `key space`, `key backspace`, `key enter`, `key esc`, `text TEXT` | Send input to the active app |
| `go /usr`, `refresh`, `key up`, `key down` | Tracker accepts six preset places and a substring filter. Listings are bounded to 64 non-hidden ASCII names of up to 61 bytes. A partial listing is marked |
| `key left`, `key right`, `save` | StyledEdit uses a 128-byte printable ASCII and newline buffer. Saves a mode 0600 session note under `notes`. Data disappears at reboot |
| `run uname`, `run date`, `run uptime`, `run id`, `run whoami` | Run one preselected system diagnostic on a PTY. No shell expansion |
| `close` | Ask the app to exit. StyledEdit refuses with unsaved changes |
| `stop` | Force the active client to exit. Unsaved edits will be lost |
| `return` | Exit the whole USB session, losing unsaved edits and restoring the previous service |

The USB reader and display loop are separate. Queue overflow ends the session. The display owner keeps the last completed client image, enforces a five-second startup deadline and waits at most two seconds for a flip event. A stalled app after startup remains visible until recovery or explicit stop. The two-page scanout path updates both generations of damage. Changes while a flip is pending coalesce into a full refresh.

Each client has a 32-descriptor limit, 96 MiB virtual address limit and a role-specific ARM64 seccomp filter. The session owner is outside those filters. All five processes share a user and group. The syscall filters do not enforce pathname confinement. The app adapters restrict locations and command names. Landlock was disabled on this kernel. This trial is for trusted local applications.

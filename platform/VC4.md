# Optional VC4 game window

The normal desktop has 27 native apps. A separate mode accepts one preconnected 640 × 480 Vulkan client alongside the usual windows. The game owns the GPU and runs in a separate process. The desktop owns scanout. No X server, Wayland compositor, screen capture, file exchange or game executable is required by the server.

## Requirements

This path depends on the Bootstrapo VC4 driver’s app-server-xlibe callbacks and its image lifetime guarantee. It is specific to this driver. Use a dedicated game process with one serialized presentation stream, no other ICD and no actual Xlib client. The adapter exports three Xlib symbol names for the driver. Mixing it with a real X connection in the same process is unsupported.

Build the session as in [PI.md](PI.md). With Vulkan and X11 development headers the [toolkit build](toolkits/CMakeLists.txt) also produces librbd-vc4.so and its test. For a standalone Linux build from the repository root use the target compiler and headers.

```sh
cc -O3 -fPIC -shared -fstack-protector-strong -pthread \
  -Wl,-z,relro,-z,now,-z,noexecstack \
  platform/client-abi/rbd_vc4.c platform/client-abi/rbd_client.c -o librbd-vc4.so
```

Set these variables for the game only.

```sh
export VK_DRIVER_FILES=/usr/share/vulkan/icd.d/rpi-vk-driver.json
export BOOTSTRAPO_VC4_WSI=app-server-xlibe
export BOOTSTRAPO_VC4_NATIVE_WSI_IMAGES=1
```

Check that the loader exposes vkCreateXlibSurfaceKHR. The installed Pi loader 1.4.360 did not expose it. The trial used an isolated Debian bookworm arm64 libvulkan1 in the game process. It did not replace the system loader.

## Preparing the first scene

The Bootstrapo benchmark forced `BOOTSTRAPO_VC4_PIPELINE_CACHE_DISABLE=1`. The [game launcher](vc4_cache.sh) removes that override and sets the driver's pipeline cache directory before the engine loads Vulkan. Run it as the game user with the game side of the socket pair already on fd 3. Use a trusted, absolute cache root owned by that user with mode 0700. Supply the exact driver library selected by the ICD. Keep `platform/use-host.sh` beside the launcher. Build the [ARM64 host adapter](PI.md#usb-desktop-trial) and set `RBD_HOST` to its installed path for the launcher and game test.

```sh
bash platform/vc4_cache.sh /run/game/cache ioquake3 \
  /usr/lib/librpi-vk-driver.so /opt/game/ioquake3
```

On a writable system choose a persistent directory under the user's private cache instead. The Pi trial used a dedicated 4 MiB filesystem in `/var/cache/rboxb-desktop/vc4.img` because the root filesystem had no unreserved space. The supervisor mounted it at the cache root with `loop,nosuid,nodev,noexec` inside a private mount namespace before dropping privileges. It unmounted it after the game exited. There is no boot mount. Only the game user should have access. The driver manages its own entries. Each game ID and driver SHA-256 gets a separate directory. This partitions data and does not authenticate the driver or isolate two processes sharing a UID. Keep the parent and driver trusted. The cache is disposable. Remove old generations only when the game is stopped.

After loading the level and materials, call `rbd_vc4_prepare(draw, scene)` once on the presentation thread. The callback draws the opening view through the real acquire and present calls below. Do this before starting the gameplay clock. It retires an active overlay first and keeps the rehearsal image out of the display path. Do not advance the simulation in the callback. Treat failure as a failed loading step. This moves first-use work into loading and can extend it. Effects absent from the view may still compile later.

For ioquake3, include [rbd_q3_prepare.h](client-abi/rbd_q3_prepare.h) after the renderer declarations. At the end of registration, after flushing pending work and when the world is available, pass a valid 640 × 480 level camera to `rbd_q3_prepare(&openingCamera)`. The engine or map supplies the initial view. The trial used the measured opening camera of one local map. No game-specific coordinates are built into the desktop.

## Controls and permissions

Click inside the focused game or press **F12** to capture input. The pointer disappears and physical relative motion no longer stops at desktop edges. F12 releases capture. The local session controller can send `game` to toggle. Focus loss, device cancellation, display dimming and switching to desktop commands end capture. The game cannot request capture over its socket.

Only the display process should have access to the seat. Launch the game without the input group, inherited device descriptors, device ACLs or another route to the keyboard and mouse. Check actual read access to event devices in the child before executing the engine. If the game can open evdev directly, input can arrive twice or reach an unfocused game. The adapter cannot revoke OS permissions the launcher grants independently.

## Launch and lifetime

1. A trusted launcher creates an AF_UNIX SOCK_SEQPACKET socket pair. Pass one end as inheritable fd 3 to rbd-session and the other to the game. Close unrelated copies. The session needs its usual private home and services. HDMI requires exclusive display ownership, a live USB link and at least 856 pixels of width. Never start a second display owner.

   | Session mode | Output and trust |
   | --- | --- |
   | `--game-headless` | Memory-only test session, no hardware seat |
   | `--game-trial` | HDMI with ordinary composited game pixels |
   | `--game-direct` | HDMI with optional hardware overlay during capture, only for a trusted renderer and driver |

2. Link the game to librbd-vc4.so or load it globally from a trusted path. Enable VK_KHR_surface and VK_KHR_xlib_surface on the instance and VK_KHR_swapchain on the device. Include [rbd_vc4.h](client-abi/rbd_vc4.h). Call `rbd_vc4_surface(fd, instance, vkGetInstanceProcAddr, &surface)`. Use a four-image 640 × 480 VK_FORMAT_B8G8R8A8_UNORM mailbox swapchain. Immediate presentation is refused.
3. Register `rbd_vc4_input(callback)` on the presentation thread. The callback receives Linux EV_KEY presses, repeats and releases, EV_REL motion and wheel events, and type zero for focus. A focus code of zero must release every held control. The adapter pumps on each presentation. An idle game can call `rbd_vc4_pump()` in its event loop. A negative result means stop. Avoid reentrant calls. For ioquake3 include [rbd_q3.h](client-abi/rbd_q3.h) once with the engine's code directory on the include path and register `rbd_q3_input`. This optional translator targets the engine's Com_QueueEvent API and a US keyboard layout.
4. Use the paired calls below for every frame on one serialized thread. Check all Vulkan return codes. A failed acquire, guard or presentation must stop that swapchain. Keep the usual Vulkan semaphore and fence waits. No image writes are allowed before the guard. The old presentation entry point always waits for the current flip.

```c
VkResult rc = vkAcquireNextImageKHR(device, swapchain, UINT64_MAX, ready, VK_NULL_HANDLE, &index);
if (rc != VK_SUCCESS) return rc;
rc = rbd_vc4_acquired(swapchain, index);
if (rc != VK_SUCCESS) return rc;
// Record and submit drawing to index. Set up presentInfo for this same image.
return rbd_vc4_present(vkQueuePresentKHR, queue, &presentInfo);
```

5. Finish GPU work, destroy the swapchain and surface, call `rbd_vc4_close()`, then close the caller-owned socket. Unload the adapter last. Supervise both children and terminate the trial on failure.

## Frame ownership

In direct mode the adapter hands the completed VC4 DMA-BUF to KMS via the desktop's private socket. No game pixels pass through CPU mapping, conversion or the compositor's snapshots on this path. Only the captured, unobscured game uses the plane. It has a fixed position during capture. The desktop validates geometry, tests the initial atomic configuration and retains at most four imported buffers of at most 4 MiB each. Releasing capture disables the overlay in a display commit. Unsupported imports fall back to the ordinary path. Never grant this mode to an untrusted peer. A writer that ignores ownership or supplies an unsignaled fence can disrupt display.

The driver holds the newest image. The game adapter also protects the prior image until the compositor confirms a matching [KMS flip](https://docs.kernel.org/gpu/drm-kms.html). The engine may render into a different image in the meantime. The server queues one atomic submission at a time. It never requests an asynchronous page flip. Before retiring a page it checks the event cookie, display controller, advancing vblank sequence and the kernel's current sequence. It reads back the primary and any active or changing overlay plane, including the disabled state. A mismatch or missing confirmation stops presentation without authorizing reuse. The primary desktop keeps both scanout pages. The display path requires identified [DRM events and sequence queries](https://docs.kernel.org/gpu/drm-uapi.html) on the target.

The [Lean model](../proofs/Scanout.lean) proves stability of held images under the ownership and completion assumptions. Primary and overlay changes share one pending ticket. An asynchronous disable holds the previous image through confirmation. A timeout stops progress with ownership intact. The model also proves the low 32-bit sequence test agrees with full counter ordering when each reference is less than half a counter cycle from the event. These results assume the kernel reports genuine flips, distinct images have distinct storage, and writers obey the handoff. A plane readback reflects the kernel's state. Neither the proof nor the trace observes pixels on the HDMI wire.

To check a physical run, set `RBD_FLIP_TRACE=1` on the desktop process and capture stdout to a fast private log. Run `bash tests/flip_trace.sh < desktop.log` after cleanly closing the game and retiring the plane. Use a single captured game with at least 123 frames. The checker compares callbacks, sequence order and overlay transitions, then reports all game intervals and the subset after 120 frames. Keep tracing off for normal use.

Without direct presentation the worker brackets its BGRA to RGBA copy with [DMA-BUF CPU synchronization](https://docs.kernel.org/driver-api/dma-buf.html). It finishes before the driver can reuse the image. Hidden windows skip conversion. The compositor snapshots client pixels before release. Timing and ownership checks cannot establish an optical guarantee about a monitor.

Run `bash tests/game_test.sh /path/to/rbd-session` as a non-root Linux user. Run CTest with the vc4 fixture enabled to exercise synthetic transfers and delayed releases. See [measured results](../RESULTS-SESSION.txt) for the physical trials. No game assets, engine executable, modified renderer binary, loader or privileged service ship here.

## Onboard scanout checks

The Pi Zero 2 W running 7.2.11-zero2w-r48 exposed no [DRM frame CRC source](https://docs.kernel.org/gpu/drm-uapi.html) on the HDMI controller. I checked all four controllers and the matching Bootstrapo kernel source. The HDMI frame counter counts refreshes and the HVS active display list identifies the latched composition. Neither value encodes the output pixels. The userspace Vulkan driver runs before scanout and cannot supply this missing measurement.

The [VC4 transposer](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/vc4/vc4_txp.c) has a dedicated display controller. The [hardware fixture](../tests/scanout.c) uses the same framebuffers and geometry on HDMI and the transposer. It waits for a confirmed HDMI flip, keeps both inputs stable, waits for a successful [writeback fence](https://docs.kernel.org/gpu/drm-kms.html), disables the transposer and checks every RGB pixel. It also checks that a stale last pixel is rejected. This tests composition with a second pass through hardware. It cannot detect a fault confined to HDMI or the panel.

The separate full-speed sweep uses the desktop's damage and page-flip path without writeback. A 32-pixel stripe moves from left to right over 360 refreshes. The observer reads the HDMI frame counter and the HVS channel 1 requested and active lists after each event. A newly submitted list can already be pending by the time the previous flip is sampled. The checker therefore compares each request with the **next** active list. If the observer is delayed, a timing or register mismatch makes the measurement inconclusive. Replay the saved [Pi log](../tests/pi-scanout.txt.gz) from the repository root without hardware.

```sh
../rboxb/bin/gzip -dck tests/pi-scanout.txt.gz | bash tests/scanout.sh --check
```

### Repeating the test

Build this optional fixture on arm64 Linux with libdrm headers or cross-compile with the same compiler and sysroot used by the desktop. It adds nothing to the desktop executable.

```sh
cc -O3 -Wall -Wextra -Werror -fPIE -pie -ffunction-sections -fdata-sections \
  -fstack-protector-strong -D_FORTIFY_SOURCE=2 -Wl,--gc-sections,-z,relro,-z,now,-z,noexecstack \
  $(pkg-config --cflags libdrm) tests/scanout.c platform/client-abi/rbd_client.c \
  $(pkg-config --libs libdrm) -o scanout
./scanout --probe
```

Build the observer with `bash platform/arm64.sh bin/arm64 rbd-observe` in the [Pi build environment](PI.md#build). On the board, set `RBD_OBSERVER` to its installed path and leave `display_log.sh` beside `scanout.sh`.

Only `--probe` can run while the desktop owns the display. For `--verify`, use an idle dedicated seat at 1920 × 1080, 60 Hz and a supervisor that restores the previous session even on failure. The supervisor runs the fixture as a non-root video user with sole DRM master access and a timeout. It pipes stdout into `bash tests/scanout.sh --observe` and saves the result. Only the observer needs read access to the two VC4 register dumps under `/sys/kernel/debug/dri/0`. Use an existing trusted read-only debugfs view or a private mount namespace. Check both exit codes, inspect the underrun and recovery counters before and after, and replay the log with `--check`. The observer is specific to this board's channel routing and sample timing.

### External capture

A lossless HDMI receiver can check the stripe downstream of the display controller. Preserve the original progressive frames, keep a one-to-one mapping of pixels and frames, and trim to the 360 frames starting with the stripe touching the left edge. Use the host checkout with the pinned compiler on `PATH` or set `RBD_ORACLE` to the built [Blood fixture helper](../tests/oracle). Feed tightly packed full-range 1920 × 1080 gray8 data to `bash tests/scanout.sh --gray`. It checks every row against the expected stripe at a threshold of 216. Scaling, brightness changes, frame duplication, timing conversion or bad trimming can also cause failures. This test detects splits that change stripe position. It cannot detect every color error, a monitor fault or behavior in untested workloads. Only synthetic streams have exercised this input so far.

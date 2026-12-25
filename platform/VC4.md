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

## Startup timing

The benchmark historically forced BOOTSTRAPO_VC4_PIPELINE_CACHE_DISABLE=1. This repeats expensive driver work on the first scene. For repeated runs, remove that override and set BOOTSTRAPO_VC4_PIPELINE_CACHE_DIR to a private cache directory owned by the game user. Use a trusted parent, mode 0700, and a separate directory per driver build. Never import a cache from another user. The Pi experiment used an isolated temporary cache. No system-wide setting changed.

A warm cache reduces the first draw cost. It cannot eliminate level loading, all first-use work or a full desktop redraw during a focus change. Measure the first scene separately from steady presentation.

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

The driver holds the newest image. The game adapter also protects the prior image until the compositor confirms a matching [KMS flip](https://docs.kernel.org/gpu/drm-kms.html). The engine may render into a different image in the meantime. The server queues one atomic submission at a time and requires a matching nonzero cookie. A timeout, duplicate or wrong completion does not grant reuse. The primary desktop keeps both scanout pages. The [Lean model](../proofs/Scanout.lean) proves stability of held images for arbitrary modeled traces under these ownership and completion assumptions. It does not verify the driver, compiler, hardware or the correspondence of every program instruction to a model step.

Without direct presentation the worker brackets its BGRA to RGBA copy with [DMA-BUF CPU synchronization](https://docs.kernel.org/driver-api/dma-buf.html). It finishes before the driver can reuse the image. Hidden windows skip conversion. The compositor snapshots client pixels before release. Timing and ownership checks cannot establish an optical guarantee about a monitor.

Run `python3 -ISu tests/game_test.py /path/to/rbd-session` as a non-root Linux user. Run CTest with the vc4 fixture enabled to exercise synthetic transfers and delayed releases. See [measured results](../RESULTS-SESSION.txt) for the physical trials. No game assets, engine executable, modified renderer binary, loader or privileged service ship here.

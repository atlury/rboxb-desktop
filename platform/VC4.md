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

## Launch and lifetime

1. A trusted launcher creates an AF_UNIX SOCK_SEQPACKET socket pair. Pass one end as inheritable fd 3 to rbd-session with `--game-headless` or `--game-trial`. Pass the other to the game, closing unrelated copies in each process. The session needs its usual private home and services. HDMI requires the same exclusive display ownership and live USB link as the standard trial and a display at least 856 pixels wide. Never start a second display owner.
2. Link the game to the adapter or load it globally from a trusted path before surface creation. Enable VK_KHR_surface and VK_KHR_xlib_surface on the instance. Include [rbd_vc4.h](client-abi/rbd_vc4.h) and call `rbd_vc4_surface(fd, instance, vkGetInstanceProcAddr, &surface)`. Check for VK_SUCCESS and stop on failure. The caller owns the socket.
3. Enable VK_KHR_swapchain on the device. Use the supported 640 × 480 VK_FORMAT_B8G8R8A8_UNORM images with mailbox presentation. Immediate presentation is refused. Close, hide and show come from the desktop. Game key bindings, relative pointer capture and resizable swapchains are outside this interface.
4. Finish GPU work, destroy the swapchain and surface, call `rbd_vc4_close()`, close the socket and unload the adapter last. A launcher must supervise both children and dispose of the session on failure.

## Why two buffers remain

VC4 retains the last presented image until the next callback returns. A duplicate descriptor keeps the allocation alive. The sleeping worker finishes reading before that image can be reused or retired. A [DMA-BUF CPU access interval](https://docs.kernel.org/driver-api/dma-buf.html) brackets the pitched BGRA to opaque RGBA copy into the RBD2 back buffer. The driver must finish rendering before the callback. A duplicate descriptor and cache synchronization alone cannot provide that guarantee.

Hidden clients skip the copy. The adapter targets 60 Hz and drops updates under backpressure. The compositor snapshots client pixels before release, composites in ordinary memory and submits only the idle KMS page. A matching [DRM page flip event](https://docs.kernel.org/gpu/drm-kms.html) must retire each submission before the next. The compositor never imports game DMA-BUFs. This costs CPU bandwidth and protects scanout from later client writes. It cannot guarantee every refresh deadline or prove the physical panel never tears.

Run `python3 -ISu tests/game_test.py /path/to/rbd-session` as a non-root Linux user. It covers the session protocol without a GPU. Run CTest with the vc4 fixture enabled to exercise the adapter with synthetic DMA synchronization. See [measured results](../RESULTS-SESSION.txt) for the separate physical trial. No game assets, patched renderer, Vulkan loader or launch service are shipped.

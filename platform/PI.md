# Pi Zero 2 W qualification

Use the data USB port and an already authorized Bootstrapo management channel. The board can remain headless. The launcher is site-local. Keep credentials, host pins and device addresses outside this repository. The tests require no boot edits, persistent installation, DRM master, keyboard or mouse.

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

For timing, alternate the option between 0 and 1 for the same `rbd-desk --live-raw` frame. Time only submission through fence completion with the monotonic clock. Each invocation creates its own resources. These timings exclude creation, pipe I/O, rendering, presentation and USB. A fence completes the copy into host memory. Physical page flips remain unmeasured.

The [ALSA PCM](https://www.alsa-project.org/alsa-doc/alsa-lib/pcm.html) check writes silence, subtracts queued delay from submitted frames and samples monotonic device status. A separate video consumer pauses for 80 ms. It skips missed 60 Hz ticks when it wakes. The result tests short-term clock progress. It cannot measure sound reaching the listener or light reaching the screen.

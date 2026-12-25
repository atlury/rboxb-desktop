# Follow-up to the c12458a desktop review

Compared c12458a with the subsequent fixes through 24e6ed9 and retested the changes below on 2026-12-25. “Confirmed” here means the reported code path existed. It says nothing about how often the symptom occurs. Tests cover selected behavior under the stated platform assumptions.

## Process boundaries

* **Metadata calls — confirmed.** [AT_EMPTY_PATH](https://man7.org/linux/man-pages/man2/stat.2.html) does not require a pathname to be empty. Reserve newfstatat for readers. Use descriptor fstat for client buffers, including the arm64 wrapper used by Blood. This avoids relying on libc’s choice of syscall.
* **Terminal — confirmed pre-exec protection gap.** Protect the five occupied tool slots 5–9 against close and descriptor replacement before execution. Restrict dup2/dup3 destinations to standard streams. Permit named PTY operations only, excluding TIOCSTI. A broad ioctl rule alone did not establish kernel support for that operation. The slots are close-on-exec. Seccomp cannot inspect a pathname through a pointer, and [execveat](https://man7.org/linux/man-pages/man2/execveat.2.html) flags and descriptor numbers alone cannot prove executable identity. The terminal and media services retain broader privileges than renderers.
* **Launch and exit — confirmed.** On failed pidfd setup the child now observes the parent closing its endpoint before it can exec. Avoid signaling a numeric PID after possible reuse. The first fix set SIGCHLD to ignore after the fork. That still left an early exit window. Renderers now set it before forking so the kernel can reap an immediately exiting service. The service restores the default disposition before launching any tools.

The Linux document fixture checks both renderer and clock service rules against the kernel. It requires successful descriptor metadata reads and an EPERM result for the reported path lookup. The terminal test also checks denial of slot close, slot replacement and TIOCSTI. These tests ran under Linux amd64.

## Timing and transport

* **Ready siblings — confirmed deferral.** A transient EAGAIN could skip other events from the same poll. Input and display loops now service the rest. Indefinite starvation was not established. Input sends have a two-second timeout and persistent saturation ends the input path.
* **Restore — confirmed.** A signal during the normal wait could enter cleanup and wait indefinitely on a TERM-resistant child. Allow three seconds, escalate to KILL when still present, then reap. Uninterruptible kernel waits can still delay exit.
* **ALSA — conditional.** The fixed priming threshold could leave too few frames queued. The earlier report did not measure a device underrun. Read the negotiated period and capacity, retry interrupts and temporary unavailability within limits, and prepare and prime again on underrun. The Linux null PCM test injects EINTR in wait, EAGAIN in write and EPIPE in delay in one playback, and requires a completed frame. Physical underrun recovery remains unmeasured.
* **Diagnostics and scene — confirmed.** Reject a failed monotonic clock read, recalculate remaining poll time on interruption and retry interrupted scene sends and receives. For a valid window and header, check the epoch before looking up a changed widget name. The socket test requires RBD_STALE for a renamed button from the prior epoch and failure for the wrong name in the current epoch.
* **PTY — conditional deadline race.** Allow a short exit grace after EOF, cap buffered output at 64 KiB and validate a command before filesystem lookup. A late EOF did not always imply an erroneous kill.
* **Agent — confirmed.** Cancel and collect the losing asynchronous task. Enforce the request size and single printable line in CLI send mode.

## Persistence and builds

* **Schedule — partly redundant.** Store the maximum observed clock at completion and make O_NOFOLLOW explicit. The earlier rollback check and exclusive create already covered the usual rollback and final-component symlink cases.
* **Trial staging — partly confirmed.** The home check existed. Validate notes before dropping privileges too. Toybox lacks --strict, so require exactly the seven expected unique digest records before checking file contents.
* **Link checks — confirmed.** Check PIE and NOW separately regardless of order. Toolkit targets now request position-independent code, stack protection, RELRO, immediate binding and a non-executable stack explicitly. Earlier effective defaults depended on the compiler and linker.

## Windows and utilities

* Validate clock, calendar, keymap and preferences reply lengths and fields. Bound Hex and Diff navigation by actual content and omit unavailable paging actions. Fit and clip the calendar header. Disable Viewer panning at 1×.
* Cache DeskCalc evaluation for painting. Surface uncertain preference persistence in the tray. Opening Deskbar cancels a pending pointer target. Alt-Tab uses the window manager's recent order on the current workspace.
* Keep keyboard focus ahead of passive hover in the tray so the indicated selection agrees with keyboard activation. This is a design choice. Correction on recheck of 24e6ed9 — two Deskbar sites still selected Calendar, Clock and Activity by number. They now use the named panel constants.

The [session results](../RESULTS-SESSION.txt) record the tested targets. Relevant checks live in tests/platform_test.py, tests/document_test.c, tests/playback_test.c, tests/tray_test.c, tests/session_test.py, tests/game_test.py and tests/vc4_test.c. These checks do not amount to a universal scheduling, sandbox or hardware proof.

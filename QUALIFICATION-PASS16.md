# Pass 16 release candidate qualification

This record covers the December 29, 2026 candidate. Its source revisions are
`rboxb` `bf55e523c73aee7328538fcc1d9b7ec1946ad559`, `rboxb-services`
`23be419e2da605d4052a1468fdab8e8777fb1036`, and `rboxb-desktop`
`517d65cda77841e742ef77fa1660d275efdb040c`. All use Blood
`11902ea066cac203fd4bf16db17514f1760ec324`. The three repository pins
passed `assurance/upgrade.sh --family` after publication.

The subsequent review found an early exit in the applet interoperability
phase. Its completion remains unconfirmed. The follow-up sources and
updated dependency pins are awaiting a new qualification run.

## Completed gates

| Gate | Result |
|---|---|
| Applet release and package manager | The [root qualification](https://github.com/atlury/rboxb/blob/bf55e523c73aee7328538fcc1d9b7ec1946ad559/assurance/QUALIFICATION.md) records 158 macOS and 300 Linux executables, 87 rejected package mutations, signed transactions, 64 cache/rollback cycles, 458 entry audits and zero disabled commands. |
| Service workers | All 59 mutations were rejected. The x86-64 integration suite passed with the published applets, fresh `rb-seal`, and the package candidate. The isolated Linux 6.1.0-59 AArch64 guest ended with `ARM64_WORKER_PASS` after unprivileged audio, signed time, Homa, iWARP, RIST and QUIC cases. |
| Desktop native | Ten Darwin executables, nine Lean proof files, 46 finite gates, seven reference frames, session and platform suites passed. All 195 faulty builds were refused: 194 mutations at check and build and one FFI refusal. [RESULTS.txt](RESULTS.txt) records source SHA-256 `a1f4ae3ca67372aa92234633817e19d9f1f52c1c3993272d60f5339c94973867`. |
| Desktop Linux | Ten x86-64 executables passed the real header ABI, seccomp, live media, agent, two-process PQC, three-process desktop, protocol fuzzing and staged negative suites. Seven PNGs matched the Darwin output byte for byte. The run ended with `ALL LINUX VM CHECKS PASSED`. |
| AArch64 builds and guest | Ten desktop components, `rbd-session`, `rbd-host`, `rbd-stream`, eight service workers, the service test driver and 25 diagnostic applets cross-built using image `sha256:5dc4459b533639bcb5f97cba2645870d6dfb7a92c2ab5bf192d0e4c07e65ad49`. Every diagnostic passed target startup and closed-output checks. The 25 hashes are in [RESULTS-ARM64.sha256](RESULTS-ARM64.sha256); all 25 checked against the final files. The isolated guest ended with `ARM64_GUEST_PASS` after six components, five frames, worker startup and five Terminal applets. |
| Bare-kernel x86-64 guests | The cold-reboot suite passed ext4 persistence, xattr, BFS journal CRC, loopback HTTP, SLiRP DNS, signed time and virtio sound. The dual-head KMS suite passed evdev input, scanout, 631,804 changed subpixels, redraw and hot-unplug checks. |
| Physical Zero 2 W | The final ARM session, audio worker, five Terminal applets and private `chroot` helper passed all nine staged SHA-256 checks. The 18-second trial rendered native 1920×1080 at 60 Hz, exited on its scheduled alarm, unmounted the document store and restored `mayonnaise-desktop`. A post-trial check confirmed the original service running, USB carrier present and all nine bundle hashes intact. |

The board bundle's `SHA256SUMS` digest is
`c69dccac043c67951dc5890fcf3577b406a015f9cc49e86f1b3a01b234363aac`.
The ARM `rbd-session` digest is
`fa9f846760c02abe0f9c098266898d5beb6ca1f3726335556df6e50d54f9ac74`.
An initial direct macOS `blood build --target aarch64-unknown-linux-gnu` for
the service test driver reached the native linker and failed. The driver used
in the passing guest was cross-linked through the same Cortex-A53 IR pipeline
as the workers.
The first board copy command used Bash brace expansion under the board's POSIX
shell and stopped before publishing the new manifest. A corrected POSIX loop
installed the remaining files; all hashes were checked before the timed trial.
The original service continued running during staging.

## Evidence and boundary

The captured native, Linux, cold-reboot, KMS, worker guest, desktop guest and
board-trial logs have SHA-256 digests, respectively:

```text
58388a5d57edbe07a092a49808bb550bb53ec962729227f2e61946da47945794
52375fa31b6dc60b361e451785b1f0f0967e290c33715650b50d8f4f06f1c025
e85151b8f2d1cc3ab45b056b9e9bfd26df840067e888238f1babd2d0d50c4b74
e7a01ea1bf92864eb6471a941f0d520514a6e2d9ec371a745e2bc165dbe088d8
2216df5e5845e34c288b17a5afa3c6600ace0476297a7ed85deed45e3b99b3ad
77602c863df9d78f81bbe272217d3e0bb4c3a00f1f04863a4e7b8551a69f6a1a
b30807a647d23d39b05e281ff90676950549d8860e05362ed514e734add6b6a6
```

All executable gates listed above passed for the pinned revisions. The
[independent cryptographic review](https://github.com/atlury/rboxb/blob/bf55e523c73aee7328538fcc1d9b7ec1946ad559/assurance/CRYPTO-REVIEW.md)
is still required before approving the experimental protocols for production.
The root `audit.sh --upstream` check did not pass because upstream Blood moved
beyond the pinned compiler during qualification; these results make no claim
about that newer compiler. Historical result transcripts describe their own
revisions.

# Optional desktop services

The [separate OS project](https://github.com/atlury/rboxb-services/tree/9da71b45f26832c9c3607f4907b8fa416887cf07) supplies the workers. The [desktop build adapter](services.sh) takes their sources from that exact Git commit in the adjacent rboxb-services checkout. Uncommitted changes in either sibling checkout do not change a pinned build.

Terminal sends a one-byte tool index to a private launcher. The request parser has no program launch calls or executable descriptors. The Media child loads one fixed worker, which installs a second syscall filter after loading. Both launchers require Landlock to restrict execution to the selected executables and system ELF loader. On kernels without it, including the original Zero 2 W test kernel, these launches fail closed. The runtime filter rejects requests to add execute permission with mprotect. Seccomp checks numbers and flags and cannot inspect the pathname. The Media launch descriptor closes on exec and its number is available to the loader and ALSA.

**Updates** manages a private installation. **Preferences → Devices** and **Drive Setup → Manage** use the account's existing permissions. Each window gets a separate Blood worker on demand. The default USB trial leaves these workers off. Virtual sessions never start them. Keymap and Media work independently.

## Review an update

![The Updates window showing a private test package changing from version 1-r0 to 2-r0](gallery/update-review.png)

1. **Check** asks [zpk](https://github.com/atlury/rboxb/blob/dcfff17edd3b216dfd7abe995ce2c495548a6d1e/zpk/TRANSACTIONS.md#repository-approvals) to check the accepted release, authenticate the local index and packages, resolve dependencies and build the proposed tree in memory. The installed files stay as they are. A dash means the package is absent on that side. Bytes are archive sizes, even for already downloaded packages. **Current** means the proposed tree matches the installation.
2. Read the installed and proposed versions. Use **Down** to read longer reports. **Update** opens a confirmation. **Cancel** returns to the report. **Confirm** sends the full 64-digit plan ID back to the same worker. Only a prefix is displayed.
3. The worker accepts only its most recent matching plan. Under publication locks, zpk compares the operation, target path, installed tree and proposed tree. An upgrade also binds the signed index and signing key. On a mismatch, inspect the changes and check again. A plan ID conveys no privileges. It carries no expiry of its own.
4. **Audit** compares managed files and permissions against package records. M marks modified content, A changed attributes, P changed permissions and X a missing entry. **Review rollback** looks for a unique predecessor of this exact tree. **Rollback** followed by **Confirm** restores that entire tree, including local files and configuration. File-only changes can have an empty package list.

Closing the window does not cancel a transaction already accepted by the worker. A lost reply or directory sync failure can mean changes are already visible. Inspect the tree, run Audit and check the rollback list before retrying. Keep independent backups.

The provider runs in a user-owned, mode 0700 directory named `updates` under the session working directory. It expects an initialized `tree`, accepted `authority/TRUST`, public `release.pub`, signed `repo/APKINDEX.tar.gz` and package files under `repo`. Supply these and a trusted clock independently. Keep signing keys off the client. The desktop does not download or accept new releases, update the running root filesystem or select a boot image.

## Device operations

| Window | Controls | System dependency and scope |
|---|---|---|
| Keymap | Standard or swapped Y/Z, disable repeat, right button primary, reverse scrolling, double pointer speed | A single byte in the private Layout file. Captured game input stays raw. |
| Media | Quieter and Louder adjust playback in 10% steps. Cycle the output while stopped. | Per-player software gain and ALSA HDMI, headphones or default PCM. No global mixer change. |
| Network | Local time | Query the local NTP responder through ntpdig. This unauthenticated measurement cannot set the clock, authorize packages or change any remote address. |
| Network | Nearby, Profiles, Status and Connect | [NetworkManager](https://networkmanager.pages.freedesktop.org/NetworkManager/NetworkManager/nmcli.html) uses an existing profile UUID. Provision Wi-Fi credentials separately. |
| Network | Static IP takes four space-separated fields such as `UUID 192.0.2.10/24 192.0.2.1 192.0.2.53`. DHCP takes the UUID. | Saves IPv4 settings in the profile. Connect activates it and may interrupt networking. |
| Bluetooth | List, discover, pair, connect and disconnect by device address | [BlueZ](https://man.archlinux.org/man/bluetoothctl.1.en) requires an appropriate pairing agent for interactive authentication. |
| USB | List, Allow or Block a numbered device | [USBGuard](https://man.archlinux.org/man/usbguard.1.en) must already permit the caller. List starts hotplug refresh while visible. A changed inventory requires a fresh selection. Policy changes are temporary. Avoid blocking the input or management connection. |
| Print and scan | List printers, inspect the queue and print the private Print.pdf to a named destination | [CUPS](https://www.cups.org/doc/man-lp.html) receives an open descriptor for a single-link 0600 document of at most 64 MiB. |
| Print and scan | List scanners and scan to a new Scan.png | [SANE](https://man.archlinux.org/man/scanimage.1.en) uses the default scanner. The worker checks PNG framing and limits the response to 16 MiB. |
| Drive Setup | Devices, Mount and Unmount | util-linux lsblk and [UDisks](https://man.archlinux.org/man/udisksctl.1.en) using a full 36-character filesystem UUID, with no interactive privilege request. |
| Drive Setup | New ext4 and Repair copy | e2fsprogs creates a 32 MiB Volume.img or repairs a private Volume.img of at most 64 MiB into Repaired.img. Only regular images are accepted. Physical disk format and repair remain disabled. |

Print and scan files live in `devices`, images in `drives`. Both directories must be private and mode 0700. Outputs use unnamed temporary files, exclusive publication and directory sync. Use a filesystem supporting O_TMPFILE and move the previous output before repeating a job. The Pi trial's 8 MiB document store is too small for these images.

## Expander

Expander delegates every operation to the optional worker in a private directory named **archives**. The desktop no longer parses tar data. The panel reports an unavailable service if the grant or worker is missing. The operator supplies the inputs. A confirmation precedes each write. Move prior outputs before repeating a request.

| Operation | Input | New output |
|---|---|---|
| Pack tar or Pack ZIP | Source directory | Outbox.tar or Outbox.zip |
| Open tar or Open ZIP | Inbox.tar or Inbox.zip | FromTar or FromZip directory |
| Seal file | Message, File.key and Peer.pub | Outbox.rbs |
| Open file | Inbox.rbs, File.key and Peer.pub | Received |
| Seal tar | Outbox.tar, File.key and Peer.pub | Outbox.rbs |
| Unseal tar | Inbox.rbs, File.key and Peer.pub | Inbox.tar |

Seal tar and Unseal tar use the chunked format. All inputs remain in place, including plaintext. Unsealing and extracting are two separate confirmations. Both formats use the same inbox and outbox names. Select the operation that matches the file format.

The first four controls require the three installed rboxb archive applets. The four file controls also require **RBD_FILE_KEYS=1** and [rb-seal](https://github.com/atlury/rboxb/blob/dcfff17edd3b216dfd7abe995ce2c495548a6d1e/linux/SEAL.md). The file controls are experimental. Only enable them for disposable data. Use a dedicated 0600 file identity and a separately verified peer public key. Never put keys inside Source. Both asymmetric algorithms are mandatory. The signature covers the header and protected contents. Each chunk has an authentication tag. The renderer never handles a key or plaintext file. An authorized controller of this window can request these operations. Leave this grant off where that authority would be inappropriate.

## Physical seats and audio

**rbd-seat physical 3</trusted/path/rbd-session** is an opt-in alternative to the USB trial. Start in a private working directory as a local user with appropriate device permissions and controlled input. The launcher verifies a root-owned session executable, sets no-new-privileges, and passes the card and accessible event devices in fixed descriptor slots. The session checks device identities, uses only those inputs and marks the descriptors close-on-exec. This path has no hotplug or seat switching. Virtual sessions and normal USB startup are unchanged. The launcher does not remove the account's own access rights.

In physical and managed mode, pass `RBD_SERVICES=1` to rbd-seat to enable the worker controls. The optional `RBD_FILE_KEYS=1` grant requires services. Supply `RBD_TIME_REPORT=8` only with the report stream described below. These grants default to off.

For input hotplug and revocation use [managed mode](https://github.com/atlury/rboxb-services#physical-seats). The launcher supplies a private sequenced-packet controller on fd 4. Input starts suspended. Wait for suspension acknowledgement before activating another session. Loss of the controller stops device delivery. The launcher retains responsibility for stdin, the display and account permissions.

Local Media validates clips and applies gain. It sends 20 ms PCM blocks to a separate root-owned **rbd-audio local** executable running as the user. Played sample counts determine the visible frame. Only the worker opens ALSA. The [remote presenter](STREAM.md#separate-audio-output) can also use this service.

## Clock sources

The local NTP reading in Preferences is informational. For a display estimate, a trusted launcher can start the [signed time client](https://github.com/atlury/rboxb-services/blob/9da71b45f26832c9c3607f4907b8fa416887cf07/NETWORK.md#signed-time-reference). Connect its report channel to a dedicated local Unix stream, wait for a successful exit and pass the prequeued report to the session on fd 8 with **RBD_TIME_REPORT=8**. The launcher must protect this handoff. The session rejects inconsistent boot times, samples with a round trip over two seconds and samples older than five seconds. A malformed grant aborts startup. This is a one-time estimate. The desktop never sets the system clock or receives clock privileges. For continuous signed samples, keep the WATCH001 report stream at the service supervisor. If enabled, SLEW0001 also belongs exclusively to that supervisor. The desktop consumes only the one-shot record.

## Installation and tests

Use the [Pi build environment](PI.md#build) and a trusted installer. Keep the OS providers separately packaged. Wi-Fi and Bluetooth link security stays in those services. The rboxb SSH and package authentication policies are unchanged.

```sh
bash platform/services.sh bin/arm64 --pi
bash platform/diagnostics.sh bin/arm64/rboxb zpk ntpdig tar zip unzip rb-seal
```

Install rbd-services and rbd-audio next to rbd-session and zpk under its sibling rboxb directory. Use root-owned, non-writable-by-others installation directories and executables. The session itself must run as an ordinary user. The trusted local launcher sets `RBD_SERVICES=1` and supplies only the private working directories needed. Keep their parent private. Each worker gets a private socket and one fixed role. Only Updates receives the pinned zpk descriptor. Preferences may receive ntpdig, and Expander receives only its selected tools. Device commands use absolute system paths and fixed argument formats. No shell, path selection or credential prompts are provided.

The renderer keeps its existing syscall filter. The new worker runs with no new privileges, a 512 MiB address-space limit and 64 descriptors. It needs broader system access than the renderer. It depends on the installed providers and their OS permissions. An on-screen confirmation guards against mistakes, and cannot establish human consent against a compromised renderer or an authorized input client. Use trusted local sessions only.

Reports are bounded to 4096 bytes. Tool deadlines are 45 seconds for device queries and 90 seconds for zpk, with a 100-second window response deadline. Check the result after a timeout. A USB inventory comparison cannot eliminate races after the final query.

Run the following as a disposable ordinary account. The desktop test needs the installed binaries above, the five Terminal commands and the stock native session. It uses temporary trees, synthetic signing keys and headless sessions. The storage test uses temporary files only. Keep the sibling `tests` directory intact. Its [Bash runner](https://github.com/atlury/rboxb-services/tree/main/tests) builds the Blood test driver for Linux x86-64 by default. On the Pi, set `RBD_TEST_DRIVER` to an executable built for Linux ARM64 with `bash ../rboxb-services/tests/build_driver.sh /path/to/driver aarch64-unknown-linux-gnu`.

```sh
bash ../rboxb-services/tests/services_test.sh /path/to/install packages desktop
bash ../rboxb-services/tests/services_test.sh /path/to/install storage archives
```


The separate project runs the clock fixture in an isolated Linux network namespace with no external interfaces. Its service tests exercise fixed roles, exclusive publication and refusal cases. ARM64 VM checks on disposable data also exercised Updates through rollback, Expander through archive and file round trips, and the native presenter with the silent ALSA sink. No physical hardware, production keys or boot settings were changed.

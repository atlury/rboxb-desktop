# The Pi desktop at native size

These are unscaled crops of 1920 × 1080 DRM scanout on the Zero 2 W. Open a PNG to inspect the 21 px title tab, 12 px text, 16 px list icons and 44 px shortcuts. [Full desktop](../pi-session.png) · [Night](../pi-night.png) · [Monitors](../pi-activity.png)

| Screen | What the capture shows |
|---|---|
| [Shortcuts](shortcuts.png) | Desktop artwork alongside the running list and live tray |
| [Terminal](terminal.png) | Clickable tabs for the five ARM64 rboxb diagnostics |
| [Calendar](calendar.png) | Week selected, month navigator, UTC marker using a USB time estimate. No appointments yet. |
| [Activity](activity.png) and [Tasks](tasks.png) | Independent CPU, USB and RAM history plus a filterable process snapshot |
| [Logs](logs.png) | Most recent 15 desktop lifecycle events, with pause and filtering |
| [Drive Setup](drive-setup.png) and [Disk Usage](disk-usage.png) | Real mounted filesystems. Blue is used, gold is reserved and green is available. Each band repeats the volume split. Directory scanning and partition changes are outside this view. |
| [To-Do](to-do.png) | Preview with selectable sample rows. |
| [Updates](update-review.png) | ARM64 VM capture of the native window with a signed test package, before confirmation. The [original design preview](updates.png) used sample rows. |

## Sources and redistribution

The [Olo gallery](https://olo-desktop.com/#apps) informed proportions, icon selection and typography. The live session includes rasterized artwork from [Olo at 7ee4746](https://github.com/benmyles/olo/tree/7ee47461d8146b72353efa8342deb86f8baed008/website/assets/icons), copyright 2026 the authors of Olo, under the [MIT license](../icons/LICENSE). The ASCII masks use [Noto Sans and Noto Sans Mono](https://github.com/benmyles/olo/tree/7ee47461d8146b72353efa8342deb86f8baed008/data/fonts), copyright 2022 The Noto Project Authors, under [SIL OFL 1.1](../fonts/OFL.txt). Include both license notices when distributing the session or atlases.

The packed files are checked by build.sh and add 92,638 bytes of asset data. They require no SVG parser or font library at runtime. To regenerate, check out that Olo revision and set OLO to its absolute directory. The icon baker uses AppKit on macOS. The [font baker](../fonts/bake.sh) uses Blood, Clang and a standalone static FreeType archive with variable font support and external codecs disabled. Set `RBD_FREETYPE_A` to its absolute path or supply it through `pkg-config` for `freetype2`. Use the pinned Blood compiler on `PATH`. Review raster differences before changing the pinned hashes.

```sh
(cd platform/icons && swift bake.swift "$OLO/website/assets/icons")
bash platform/fonts/bake.sh "$OLO/data/fonts/NotoSans[wght].ttf" "$OLO/data/fonts/NotoSansMono[wght].ttf"
```

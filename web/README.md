# The web flasher

A static page: esptool-js over Web Serial writes a release to the board from Chrome or Edge on a computer. Nothing here is deployed; it runs from your own machine.

```bash
bin/figos web --release dist/figos-0.1.0-waveshare-amoled-1.75c     # http://localhost:8823, serving that release folder
```

The page reads `releases/latest/manifest.json` from its own site, or `?manifest=PATH` (same site only), or a release folder you open from disk. Every image is checked against its SHA-256 before the board is touched, and read back by MD5 after writing.

| Choice | When | What it writes |
| --- | --- | --- |
| First install | no figOS on the board | erases the whole flash, then the partition images |
| Update | figOS with the same partition table | the partition images only; `nvs`, `storage`, `figstore` and every other partition stay |
| Factory erase | any board, after typing `erase` | erases the whole flash, then the partition images |

An update needs the board's partition table to equal the release's. A board on an older layout is told to use `bin/figos-board migrate`, which keeps its data. A wrong chip or a flash smaller than the release needs is refused before anything is written. The page never writes the merged image: it would cover `nvs` at 0x9000.

For 16 MB boards, select **Elecrow CrowPanel 1.28** or **LILYGO T-Encoder Pro** before connecting, and open the
matching board's release. Their flash sizes and partition layouts are identical; neither identifies the hardware.
The selection is the user's assertion, not an electronic model check. Changing it disconnects and requires reconnecting.
T-Encoder support is experimental; see [bring-up notes](../docs/t-encoder-pro.md).

Tested browsers: none against a board yet. Web Serial exists in Chrome and Edge on macOS, Linux and Windows. It doesn't exist in Safari, Firefox or on phones.

## Without a browser

In the release folder:

```bash
pip install esptool
esptool.py --chip esp32s3 -p PORT write_flash @flash_args        # update: settings stay
esptool.py --chip esp32s3 -p PORT erase_flash                    # first install or factory erase: then the line above
```

`figos-<version>-<board>-merged.bin` is the same images as one file for `write_flash 0x0`, for an erased board only.

## Wi-Fi

After an install the page waits for the board to start, asks it over the same cable which networks it sees (Improv
Wi-Fi, `improv.js`; the firmware's side is `components/figos/core/improv.c`), and sends the one picked with its
password. The board says whether it joined; it saves the network only then. For a board that already runs figOS,
"Connect for Wi-Fi" does the same without installing. Releases say `"improv": true` in the manifest. Without a
computer, the board's Settings › Wi-Fi › Set up from a phone starts a hotspot (design/os/wifi-setup.md).

## Tests

`node --test 'web/test/*.test.mjs'`: the plan (manifest checks, what each mode may do and write) and the Improv packets. `node web/test/flasher.browser.mjs` (Playwright, with Chromium or Chrome): the page with a fake board, an install kept to its release while the page is used, and a release whose partition table isn't its manifest's. No workflows run in this repository: run them on your computer.

Third-party: esptool-js 0.7.0 (Apache-2.0, `vendor/`), which bundles pako 2.1.0 (MIT, with zlib's notice; `vendor/pako-LICENSE`), Mona Sans and Monaspace Neon (OFL, `fonts/`).

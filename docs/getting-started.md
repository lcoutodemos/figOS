# Getting started

This page covers the tools to install, the simulator, flashing each board, Wi-Fi and the time. Run every command from
the repository's root. On Windows, write `bin\figos` and `bin\figos-board` (the `.cmd` launchers next to the scripts).

## 1. Check the computer

```bash
bin/figos doctor
```

`doctor` checks the simulator's tools and the board's tools separately, and prints the exact command for each thing
that is missing. The simulator needs no ESP-IDF: without it, doctor says the simulator is ready and exits 0.
`bin/figos doctor --board` also exits 1 until the board's tools are ready. Its output on a computer with everything
installed and two boards plugged in:

```
Simulator: the simulator and the tests (bin/figos sim, check)
  ok    Python          3.14.5
  ok    clang, make     /usr/bin/clang
  ok    sdl2-config     /opt/homebrew/bin/sdl2-config
  ...
Board: building for a board and flashing it (ESP-IDF)
  ok    ESP-IDF         5.5.2
  ok    esptool         esptool.py v4.12.0
  need  Board           several boards on USB: /dev/cu.usbmodem101, /dev/cu.usbmodem1101; choose one with --port PORT or FIGOS_PORT=PORT
The simulator is ready: bin/figos sim
```

## 2. Install the prerequisites

### macOS

- The simulator: `xcode-select --install` (clang, make, zlib, git), Python 3.9 or newer, then
  `brew install sdl2 ffmpeg resvg`. SDL2 is for the window (without it the simulator runs headless), ffmpeg for GIFs
  and films, resvg for app icons.
- The board: ESP-IDF 5.5.2 in `~/esp/esp-idf` (or set `IDF_PATH`), with Espressif's macOS prerequisites:

  ```bash
  git clone -b v5.5.2 --recursive --depth 1 --shallow-submodules https://github.com/espressif/esp-idf.git ~/esp/esp-idf
  ~/esp/esp-idf/install.sh esp32s3
  ```

### Linux

The tools and `tools/host/Makefile` handle Linux, but Linux is **not yet tested** beyond one check: the host harness
builds with clang on Ubuntu 24.04 and runs a scenario headless. The window, `make test`, `figos check` and the films
are untested there.

| What | Debian, Ubuntu | Fedora | Arch |
| --- | --- | --- | --- |
| Needed: clang, make, zlib, xxd, Python, Git | `sudo apt install clang make zlib1g-dev xxd python3 git` | `sudo dnf install clang make zlib-devel vim-common python3 git` | `sudo pacman -S --needed clang make zlib vim python git` |
| The window (SDL2) | `libsdl2-dev` | `SDL2-devel` | `sdl2` |
| GIFs and films | `ffmpeg` | `ffmpeg-free` | `ffmpeg` |
| `figos sim --net` (libcurl) | `libcurl4-openssl-dev` | `libcurl-devel` | `curl` |
| App icons | `cargo install resvg` | `cargo install resvg` | `resvg` |

On older Debian and Ubuntu releases xxd is in `vim-common`. For the board: ESP-IDF 5.5.2 in `~/esp/esp-idf` with
Espressif's Linux prerequisites, then `install.sh esp32s3`, as on macOS. Your user needs the `dialout` group for
`/dev/ttyACM*` (on Arch, `uucp`); `bin/figos doctor` says so. `figos sim --link` is macOS only.

### Windows 10 and 11

From PowerShell or cmd:

- Python 3.9 or newer (`winget install -e --id Python.Python.3.13`) and Git (`winget install -e --id Git.Git`).
- ESP-IDF 5.5.2, from a plain PowerShell window (its installer refuses MSYS and Git Bash):

  ```powershell
  git clone -b v5.5.2 --recursive --depth 1 --shallow-submodules https://github.com/espressif/esp-idf.git $HOME\esp\esp-idf
  $HOME\esp\esp-idf\install.ps1 esp32s3
  ```

- The simulator and tests build with MSYS2's clang: `winget install -e --id MSYS2.MSYS2`, then

  ```powershell
  C:\msys64\usr\bin\pacman -S --needed make vim mingw-w64-clang-x86_64-clang mingw-w64-clang-x86_64-SDL2 mingw-w64-clang-x86_64-zlib mingw-w64-clang-x86_64-curl mingw-w64-clang-x86_64-ffmpeg mingw-w64-clang-x86_64-resvg
  ```

  `bin\figos` runs make in MSYS2 itself (set `MSYS2_ROOT` if it isn't `C:\msys64`).
- The board is a COM port (`bin\figos-board ports` lists it). Windows 10 and 11 need no driver.

On Windows the simulator does not check task stacks, and installable WebAssembly apps do not run in it yet.

On every computer, the frame budgets `smooth` and `no stalls` scale the computer's drawing time by one factor
(`draw_scale`), fitted on the maintainers' 14-inch MacBook Pro. A slower or busy computer can fail a correct app on
them. `FIGOS_HOST_TIMING=warn` prints those budgets as warnings instead of failures. The board is the real judge of
speed.

## 3. Run the simulator

```bash
bin/figos sim                           # the whole firmware in a window (Waveshare, 466 × 466)
bin/figos sim --profile crowpanel-1.28  # the CrowPanel build (240 × 240, the knob and the LEDs)
bin/figos sim --profile t-encoder-pro  # experimental LILYGO build (390 × 390 AMOLED, touch and crown)
bin/figos sim timer tour                # one app's scripted run, headless
```

In the window the mouse is the finger, Up and Down are the two buttons, P takes a screenshot, R records, and Esc quits.
In the CrowPanel and T-Encoder builds the mouse wheel or `[` and `]` turn the knob, and `\` or Enter presses it.
The T-Encoder has no separate bottom button: its crown goes Home, then opens the launcher, then selects the focused app.
Hold it for an app action, or longer for the power menu when the app doesn't take the hold.

A scripted run prints the paths of everything it wrote: the shots, a contact sheet, films, a GIF and an MP4, and the
cost model's report (`report.json`). Open `contact.png` to see every shot on one sheet.

To drive a running simulator from another terminal, start it headless and send it commands:

```bash
bin/figos sim --headless &
bin/figos dev open timer
bin/figos dev shot after-open           # prints the PNG's path
bin/figos dev quit
```

## 4. Flash a board

Plug the board in over USB-C. `bin/figos-board flash` builds the firmware and flashes it. It reads the chip's flash
size first (32 MB selects the Waveshare 1.75C). **16 MB is ambiguous:** pass `--board crowpanel-1.28` or
`--board t-encoder-pro`; without a model it refuses before building or writing. Builds have separate folders
(`build/`, `build-crowpanel/`, `build-t-encoder-pro/`). The tools refuse a chip too small for the image, but
cannot electronically distinguish the two 16 MB boards: choose the model on your desk. It exits
nonzero on any failure. No button needs to be held.

Flashing figOS replaces the board's factory firmware. The first time, `flash` prints the chip, its flash size, the board
it will flash as and what it overwrites, and asks you to type `yes` (`--yes` skips the question). To keep the factory
firmware, read the whole flash into a file first, from ESP-IDF's environment (`. ~/esp/esp-idf/export.sh`); a 32 MB
chip takes several minutes:

```bash
esptool.py --chip esp32s3 -p PORT read_flash 0 ALL backup.bin    # later: esptool.py --chip esp32s3 -p PORT write_flash 0 backup.bin
```

**A LiPo battery:** the Waveshare 1.75C has a battery connector. figOS doesn't verify charging with a battery fitted, and
it has no low-battery cutoff: it doesn't turn the board off when the battery runs low. Don't leave a board with a
battery charging unattended, and unplug the battery when you store the board.

With one board on USB, it is found. With several, the tools stop and ask; list the ports and name one:

```bash
bin/figos-board ports
FIGOS_PORT=/dev/cu.usbmodem101 bin/figos-board flash      # or --port PORT
```

### Waveshare ESP32-S3-Touch-AMOLED-1.75C

```bash
bin/figos-board flash                                     # or: --board waveshare-amoled-1.75c
```

By hand: `. ~/esp/esp-idf/export.sh && idf.py build`, then `idf.py -p PORT flash`.

### Elecrow CrowPanel 1.28"

```bash
bin/figos-board flash --board crowpanel-1.28
```

By hand: `FIGOS_BOARD=crowpanel-1.28 idf.py -B build-crowpanel build`, then `idf.py -B build-crowpanel -p PORT flash`.
In PowerShell set `$env:FIGOS_BOARD = "crowpanel-1.28"` first: PowerShell splits `-DFIGOS_BOARD=crowpanel-1.28` at
the dot.

On the CrowPanel the knob's press is home, the knob's turn scrolls and sets values, and the BOOT button on the back is
the bottom button (the launcher; held, the power menu).

### LILYGO T-Encoder Pro (experimental)

```powershell
bin\figos-board flash --board t-encoder-pro
# Or build by hand in an ESP-IDF environment:
$env:FIGOS_BOARD = "t-encoder-pro"
idf.py -B build-t-encoder-pro build
```

In a POSIX shell: `FIGOS_BOARD=t-encoder-pro idf.py -B build-t-encoder-pro build`.
The click is GPIO0/BOOT, not a second bottom button. Turn to scroll or change values; click for Home/launcher/select.
Both original and replacement panel/touch variants are targeted, but physical bring-up is unverified.
See [T-Encoder support, gaps and verification](t-encoder-pro.md) before flashing.

### Without a build

No prebuilt release is published yet, so flashing needs a build of your own. Build once (`bin/figos-board flash` or
`idf.py build`, above). Then, in ESP-IDF's environment, write the merged image and make a release folder from the build:

```bash
idf.py merge-bin                                               # build/merged-binary.bin: every image in one file
python3 tools/board/make-release.py --build build --out dist   # dist/figos-VERSION-BOARD/: the images, manifest.json, SHA256SUMS
```

`make-release.py` copies `build/merged-binary.bin` into the folder and stops with an error when the file is missing.
For the CrowPanel, run `FIGOS_BOARD=crowpanel-1.28 idf.py -B build-crowpanel merge-bin`, then
`python3 tools/board/make-release.py --build build-crowpanel --board crowpanel-1.28 --out dist`.

That folder can then be flashed on a computer without ESP-IDF. `web/` is a web flasher for it, from Chrome or Edge, and
`web/README.md` has the same steps with `esptool.py` alone. The web flasher has not been tested against a board yet.

### After flashing

```bash
bin/figos-board version          # the firmware's version and commit
bin/figos-board log 40           # the board's last log lines
bin/figos-board shot out.png     # what was sent to the panel, as a PNG
```

These go through a serial reader (`bin/figos-board serial`, started on demand) that owns the board's USB serial port
while it runs. Its files are in `~/.figos/board` (`FIGOS_BOARD_DIR` changes it).

## 5. Wi-Fi

Wi-Fi is needed for the time from the network, Weather and figOS Link. There are three ways to give the device a
network. Each uses Improv Wi-Fi or the device's own hotspot, and the network is saved only after the device has
joined it. The device keeps up to four networks.

1. **From the command line, over USB:**

   ```bash
   bin/figos-board wifi
   ```

   It asks for the network's name (offering the computer's current network when it can read it) and its password,
   which is typed in the terminal and not shown. The device says whether it joined.
2. **From the web flasher**, after an install or with "Connect for Wi-Fi" on a board that already runs figOS (Improv
   Wi-Fi over the same cable). Not yet tested against a board.
3. **From a phone, without a computer:** on the device, Settings › Wi-Fi › Use your phone. The device starts a WPA2
   hotspot named `figOS-XXXX` with a new password each time, and shows two QR codes in turn:
   1. Scan code 1 with the phone's camera and join. The phone warns that the network has no internet; that's expected.
   2. When the device shows "2 of 2", scan code 2, or open `192.168.4.1` in the browser. If the phone opens a sign-in
      page by itself first, use that.
   3. Pick your network and type its password. The device joins it, says "Connected", and stops the hotspot.

   Tried with an iPhone (iOS 18). The phone's sign-in page sometimes opens on its own, after 10 to 80 seconds, and
   sometimes not at all; that is the phone's choice, which is why code 2 exists.

## 6. The time

None of the supported targets uses a real-time clock, so the device does not know the time after it powers on. Until it does, the
watch face and the clock say "Time not set". It gets the time in three ways:

- **Wi-Fi:** from SNTP (`pool.ntp.org`, `time.apple.com`) once the device is on a network.
- **USB:** the serial reader (`bin/figos-board serial`, which the other `figos-board` commands start) sends the
  computer's time and time zone when it connects and at each boot of the board.
- **By hand:** Settings › Date & time, on the device.

The time zone is UTC until one is chosen in Settings › Date & time.

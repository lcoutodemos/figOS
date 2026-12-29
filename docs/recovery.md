# Recovery

What figOS does when an app or the firmware fails, and what you can do from the device and from a computer.

## What the device does on its own

Every boot records why the last one ended (a power-on, a restart, a crash, a watchdog). The board's log shows it as
`recovery: boot: <why>`, and `bin/figos-board log` prints the log.

- **An app blamed for a crash.** A panic or a watchdog reset inside an app's callback, its `on_start` included, is
  blamed on that app. A panic is blamed only when the core dump is whole, is this firmware's, and shows the frame loop
  crashed.
- **Quarantine.** An app blamed twice without an hour of uptime in between is turned off. It stays installed but does
  not start. Turn it back on in Settings › System, or from the safe-mode screen ("Turn on NAME"); it starts after a
  restart. Up to 8 apps can be turned off this way.
- **Safe mode** after four faulty boots in a row (the count is cleared by a minute of uptime). Only the system starts:
  no apps, no Wi-Fi, no figOS Link. The screen says why and offers Restart (start normally), the apps that were turned
  off, and the resets below.
- **Unreadable settings** also start safe mode. The settings partition is left as it is; only a factory reset erases
  it.
- **An installed WebAssembly app** that faults (an access outside its memory, a stack overflow, a division by zero, a
  callback past its time) is closed on the next frame with a notification that says why, for example "It went outside
  its memory." The device does not restart and the app is not quarantined; opening it again starts it fresh.

## Starting safe mode by hand

- **The bottom button five times within 3 seconds**, in the first 10 seconds after boot. On the Waveshare board this
  is the lower side button. On the CrowPanel use BOOT on the back. On the StopWatch use blue B.
  After a boot that ended in a fault, the
  OS waits 2 seconds before starting any app so there is time for this.
- **Settings › System › Restart in safe mode.**
- **The console**: `safe` (over USB: `bin/figos dev --target board console safe`).

To leave safe mode: Restart on the safe-mode screen, or Leave safe mode in the power menu (hold the bottom button).

## Resets

In Settings › System, and on the safe-mode screen:

| Reset | What is erased | What stays |
| --- | --- | --- |
| Reset network | the saved Wi-Fi networks | apps, their data, pairings |
| Reset app data | every app's data and settings | Wi-Fi, pairings, the device's own settings |
| Factory reset (asked twice) | everything: settings, Wi-Fi, apps' data, pairings with computers, notes not yet sent to a computer | the firmware |

Each reset is written to a journal first and runs after a restart. If the power is cut or it fails part way, the next
boot goes to safe mode, which offers "Try the reset again" (it continues where it stopped) or "Cancel the reset".

The console has the same resets: `reset network`, `reset appdata`, `reset factory`.

## Hardware recovery

On the Waveshare board, **holding the top button for 10 seconds always turns the board off**. The power chip (AXP2101)
does it, whatever the firmware is doing. Unplug the CrowPanel to turn it off.

On the [M5Stack StopWatch](stopwatch.md), use the separate power key. A single press resets the running
board and a double press turns it off. For ROM download mode connect USB-C, hold the power key until the
green LED blinks and release. Yellow A and blue B are separate application buttons.

### Wrong firmware model

The StopWatch and CrowPanel share layout 2-16. If the installer reports a conflict, first check the
physical model and the selected release. Only if the wrong firmware is already installed on this layout,
back up the flash, enter download mode and build for the correct model in its own directory.
Use `idf.py -B BUILD_DIR -p PORT app-flash` to replace only the application. This bypasses the model check.

## Over USB

A board that seems silent is usually still running: the USB serial link stops answering while the firmware runs. The
serial reader resets the USB link by itself when a command goes unanswered for 4 seconds. Only macOS has this
automatic reset; on Linux and Windows the reader keeps waiting. By hand:

```bash
bin/figos-board recover
```

On macOS this resets the USB link from the computer, and the firmware keeps running. If that does not bring the
board back, or on Linux and Windows, it reaches the chip's ROM loader over USB and restarts the chip. No button needs
to be held.

**Reflash.** `bin/figos-board --board ID flash` (choose `m5stack-stopwatch`, `crowpanel-1.28` or
`waveshare-amoled-1.75c`) reaches a board whose firmware
crashes or loops at boot: it tries the classic reset and then the USB unit's own reset, four rounds, waiting up to 20
seconds for the port after each. A build that failed is never flashed. A flash that was cut leaves "No bootable app
partitions" in the log: flash again. Flashing keeps settings and data.

The first flash of figOS replaces the board's factory firmware, and nothing in figOS can bring it back. To keep it,
read the whole flash into a file before that first flash, from ESP-IDF's environment:
`esptool.py --chip esp32s3 -p PORT read_flash 0 ALL backup.bin`. `esptool.py --chip esp32s3 -p PORT write_flash 0
backup.bin` writes it back.

**Erase everything** over USB, settings included, then flash:

```bash
. ~/esp/esp-idf/export.sh
esptool.py --chip esp32s3 -p PORT erase_flash
bin/figos-board flash
```

The web flasher's "Factory erase" does the same from a browser (not yet tested against a board).

## Crash reports

```bash
bin/figos-board log 200          # the board's recent log
bin/figos-board coredump         # the last core dump, decoded with the ELF that was flashed
```

The console also has `boot` (the boot record), `logs [N]` (the redacted log ring), `coredump info|erase`, and test
commands that cause each kind of failure: `crash panic`, `crash boot`, `crash app ID [hang] [start]`.

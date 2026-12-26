# LILYGO T-Encoder Pro (experimental)

The initial gap was not a disabled encoder: there was no T-Encoder board driver, firmware target or simulator
profile. The existing OS already supports a clickable rotary crown, including lists, controls and launcher focus.
This target connects that contract to the board rather than adding an app-specific input API.

Hardware references: [product](https://lilygo.cc/en-us/products/t-encoder-pro),
[vendor source and pin map](https://github.com/Xinyuan-LilyGO/T-Encoder-Pro/tree/arduino-esp32-libs_V3.0.7).
The ESP32-S3R8 has 16 MB flash and 8 MB octal PSRAM; the round AMOLED is 390 x 390 pixels.
Firmware bring-up has **not** been verified on a physical device. Do not treat simulator results as electrical,
touch-axis, panel-timing or encoder-debounce verification.

## Input contract

| Input | Result |
| --- | --- |
| Rotate | Active control or focused control, otherwise the screen's list; launcher focus; tiles/notifications on the face |
| Click in an app | Home (the watch face), not the app's primary action |
| Click on the face | Launcher |
| Click in the launcher | Open the focused app |
| Hold | Offered to the app at 360 ms; if untaken, the power menu after 800 ms |
| Click with an overlay open | Dismiss the overlay first |
| Rotate, click or touch with the screen off | Wake only; consume that first input |

The encoder click and BOOT are the **same GPIO0**. There is no separate bottom button; RESET resets the chip and is
not an OS input. Swipe up on the face also opens the launcher; swipe from the left edge goes back.
Holding BOOT/click during reset enters the ESP32 download boot mode rather than an app action.

## Firmware and simulator

From the repository root, with the prerequisites in [Getting started](getting-started.md):

```powershell
bin\figos sim --profile t-encoder-pro
bin\figos sim firmware tools\host\scenarios-390\t-encoder.scn --profile t-encoder-pro --no-video
bin\figos-board flash --board t-encoder-pro
```

The simulator compiles at 390 px in `tools\host\build-390`. App geometry remains in the 466 px reference space.
Mouse wheel or `[` / `]` rotates; Enter or backslash clicks; `bin\figos dev knob hold 1.1` holds it.
No LEDs, IMU, microphones, audio codec, battery gauge or second button are advertised.
Apps requiring missing peripherals are omitted, just as on CrowPanel.

Manual build in an ESP-IDF 5.5.2 PowerShell environment:

```powershell
$env:FIGOS_BOARD = "t-encoder-pro"
idf.py -B build-t-encoder-pro build
idf.py -B build-t-encoder-pro merge-bin
python tools\board\make-release.py --build build-t-encoder-pro --board t-encoder-pro --out dist
```

In a POSIX shell use `FIGOS_BOARD=t-encoder-pro idf.py -B build-t-encoder-pro build`; the host makefile also
accepts `make SIZE=390`. The target uses `sdkconfig.defaults.t-encoder-pro` and `partitions-16mb.csv`.
In `tools\host`, `make SIZE=390 test-encoder` checks the input tour and compares every damage-limited frame
with a fresh full render. It writes `build-390\encoder\contact.png` for visual inspection.

**Always name the model when flashing a 16 MB board.** CrowPanel has the same flash capacity and partition layout.
Automatic selection now refuses that ambiguity; use `--board crowpanel-1.28` for CrowPanel.
The web flasher likewise requires model selection and a matching board-specific release. The user must identify
the hardware; neither flash size nor the partition table proves which model is connected.
Build folders record their model in `figos-board.txt`; the CLI and release builder refuse mismatched model labels,
and CMake refuses to reuse a stamped folder for a different board.
Back up the factory flash before replacing it. No hardware is flashed by the simulator tests.

## Driver and variants

| Part | Wiring / implementation |
| --- | --- |
| Panel | QSPI clock 12, D0 11, D1 13, D2 7, D3 14, CS 10, reset 4; enable 3 high |
| Original panel | SH8601 with CHSC5816 touch at I2C 0x2E |
| Replacement panel | CO5300 with CST816 touch at I2C 0x15 |
| Touch | SDA 5, SCL 6, interrupt 9, reset 8 |
| Encoder | A 1, B 2; hardware PCNT quadrature counter, default two edges per step |
| Click | GPIO0 active low with pull-up |
| Buzzer | GPIO17 held low; sound and vibration not implemented |

Touch address selects the panel initialization. `lcd.panel=sh8601` or `co5300` overrides that selection after a restart
(useful if touch fails to probe). Both panels use QSPI DCS window/pixel transport through the CO5300 IDF component;
the SH8601 uses its own reduced command sequence, not the CO5300 vendor-page commands.
The panel starts dark, is cleared, then brightens.

Settings `knob.cpd` (1..8, default 2), `knob.dir` (-1 reverses), `tp.mx` / `tp.my` (1 mirrors) and `pclk`
(10..80 MHz, default 40) take effect after restart. Diagnose with console `knob`: raw count, edges per step and click.
Console injection supports `in knob +N`, `press`, `hold`, `down`, `up`, and touch injection. PCNT counts rotations
between frames instead of relying on frame-rate GPIO sampling.

## Remaining gaps and bring-up checklist

Buzzer/vibration feedback, battery sensing, software power-off and display TE synchronization are not implemented.
The power menu uses Lock rather than promising to disconnect power. Performance and free-memory estimates are
uncalibrated; the profile records these limits and hardware verification status.

1. Build and flash explicitly for this model, preserving a factory backup. Verify boot, RGB order, brightness,
   sleep/wake and clean redraws on **each** panel variant.
2. Verify taps near 12 and 3 o'clock with real fingers and `trace on`; injected taps bypass touch hardware.
3. Use `knob` to verify one detent in each direction, rapid turns and stationary bounce. Check click versus hold;
   one click must not also invoke a nonexistent bottom button.
4. With the screen off, test touch, click and rotation waking in both directions. Check that the wake event does
   not also launch an app or change a value. Test untaken holds reaching the power menu.
5. Run the 390 px regression above, inspect its contact sheet, then measure panel/frame times and free memory on
   the physical board. Record dated results in `tools\figos\profiles\t-encoder-pro.json`.

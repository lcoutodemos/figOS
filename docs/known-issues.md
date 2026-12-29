# Known issues

figOS v0.1 is a developer preview. This page lists what the hardware can't do, what has not been checked on a board,
and what is not built yet.

## Hardware limits

The Waveshare 1.75C and the CrowPanel:

- **No real-time clock.** After power-on the device does not know the time until it gets it from Wi-Fi, from a
  computer over USB, or by hand (Settings › Date & time). Until then the clock says "Time not set". The Waveshare
  1.75C's real-time clock chip (PCF85063) is not fitted on that variant.
- **No vibration motor.** Alarms and notifications use sound (Waveshare) or the LEDs (CrowPanel).
- **Internal RAM is tight.** About 30 KB of internal RAM is free with Wi-Fi up, and Wi-Fi and TLS need it. The frame
  loop logs a warning when the lowest free amount falls under 30 KB.

Elecrow CrowPanel 1.28":

- No motion sensor, speaker, microphones, battery or power chip. Apps that need them (Level, Tilt Maze, Notes) are
  left out of its launcher. There is no Turn off: the power menu offers Lock instead.

M5Stack StopWatch:

- The battery percentage is a voltage estimate. The M5PM1 does not report load current.
- It shares a flash size and partition layout with the CrowPanel. Choose the exact model before writing firmware.

Waveshare ESP32-S3-Touch-AMOLED-1.75C:

- figOS needs the 32 MB flash variant. `bin/figos-board flash` refuses a smaller chip before writing anything.
- No knob and no LEDs.

## Not yet verified on a board

From the board profiles (`tools/figos/profiles/`):

- **Waveshare 1.75C: the speaker.** No record of the sound being heard.
- **Waveshare 1.75C: charging.** The charging and USB-power states have never been checked with a battery fitted.
- **Waveshare 1.75C: touch at the edges.** The touch mapping near the glass's edge has never been recorded.
- **CrowPanel: touch mapping.** The mapping was checked by hand once: taps land on what they touch, and a swipe in
  from the left edge goes back. No automated test covers it.
- **CrowPanel: the knob's direction and counts per detent** were checked by hand once. No automated test covers them.
- **CrowPanel: frame times.** The simulator's cost model is calibrated against the Waveshare board only; for the
  CrowPanel its estimates use the Waveshare's figures.
- **CrowPanel: installing a WebAssembly app.** The runtime is in the CrowPanel firmware; installs over USB have been
  tested on the Waveshare board.

- **StopWatch**. The first hardware tests used the CST820B revision. The alternate CST9217 has
  report-decoder tests and still needs an on-device check. The simulator uses measured panel timing
  and memory, with estimated draw costs. Current draw and runtime need a metered test.
  See [StopWatch hardware checks](stopwatch.md) for what the board can measure.

Tools and setup:

- **The web flasher** (`web/`) has not been tested against a board. It checks a release against its own manifest (SHA-256, layout, partition table), not who published it: open only releases you built or downloaded from figOS. It reads a release file whole before checking its size, and it follows redirects on the site it was opened from.
- **Wi-Fi from a phone** (the hotspot) takes two QR codes: one joins the hotspot, the other opens the setup page. A
  phone opens its sign-in page on its own only sometimes (iOS: after 10 to 80 s, or not at all), and the device can't
  make it. Tried with an iPhone (iOS 18), not yet with an Android phone.
- **Linux**: the host harness builds with clang on Ubuntu 24.04 and runs a scenario headless. The simulator's window,
  `make test`, `figos check` and the films are untested on Linux.
- **Battery**: the low-battery warning is a tint on the battery complication at 15 %. There is no critical level and
  no automatic power-off; a board with no battery reads 0 %.

## Performance

The board refreshes at 59.4 Hz, so a frame that takes over two refreshes (33.65 ms) drops the screen under 29.7 fps.
The simulator estimates each frame's time on the board with a cost model (design/os/performance.md, "The cost model"),
fitted to four board measurements with about 27 % error. These are its numbers:

- **The OS's transitions miss 29.7 fps.** Pushes, pops, the top bar's blind, dialogs and system screens are the OS's
  motion, and `tools/host/os-motion.txt` records each scenario's share of OS frames over two refreshes and its worst
  frame. Examples: opening an app and sliding (`p4-open-then-slide`) 13 % and 79 ms; the launcher (`p2-launcher`)
  19 % and 62 ms; quick settings (`p4-quick-settings`) 23 % and 75 ms; Settings' system screens (`p2-system`) 56 % and
  124 ms; figOS Link's pairing and dialogs (`p3-link`) 66 % and 130 ms; the time screens (`p10-time`) 73 % and 240 ms.
  `figos check` reports these as one `OS motion` line and doesn't count them against an app.
- **Toolkit lists scroll at about 15–20 fps.** A `fig_list` that scrolls takes three refreshes for most frames (14.9 to
  19.8 fps). The board agrees: its pacing lines show the same lists at mostly three refreshes a frame.
- **Reference apps with a `smooth` line in their `allow.txt`**, and why:
  - Notes, Controller and Sample UI (its list, list rows and sections pages): their lists scroll at 14.9–19.8 fps,
    the toolkit list above.
  - Notes' note and Sample UI's text view: the text view scrolls at 19.8 fps.
  - Timer: paging between Timer, Stopwatch and Alarm draws two pages in one frame, 8.5–19.8 fps (and a `no stalls`
    line for its heaviest frames, 100–110 ms).
  - Sample UI's twin wheels, slice chart and completing ring: these circular controls move at 14.9–19.8 fps (the
    wheels and the slice chart also carry `no stalls` lines for the first frame of a drag).
  - 2048: the game-over scrim fades over the whole board at 19.8 fps for 17 frames.
  - Orbit (`smooth@240`): the CrowPanel measured 52 fps, and the 240 px cost model is uncalibrated.

The timing budgets depend on the computer: they scale the computer's drawing time by one factor (`draw_scale`) fitted
on the maintainers' 14-inch MacBook Pro, so a slower or busy computer can fail a correct app. `FIGOS_HOST_TIMING=warn`
prints them as warnings. The board is the real judge.

## Not built yet

- Updates over the air. Firmware updates go over the USB cable.
- Bluetooth, and notifications from a phone.
- A first-run setup (Wi-Fi, the time zone) before the gesture tour. The gesture tour itself is built: it runs on the
  first start, its Skip button ends it at once, and Settings › Gestures starts it again (`sys/tour.c`).
- For installed WebAssembly apps: signing, permissions asked at install, installing over figOS Link, more than one
  screen per app, the knob, lists, the toolkit's controls, the top bar, dialogs, notifications and HTTPS. A callback's
  250 ms limit is checked only when the app calls the OS; a loop that makes no calls runs until its instruction budget
  (1.5 million instructions, about 250 ms on the board).
- Installed WebAssembly apps in the Windows simulator.
- Task-stack checks in the Windows simulator.
- `figos check --profile crowpanel-1.28` compares no goldens: there are none at 240 px yet.

## Limits by design in v0.1

- At most 32 apps, of which at most 16 are installed.
- C apps run in the same address space as the OS: an app id organises storage and routing, it is not a security
  boundary. Only installed WebAssembly apps are sandboxed.
- The C SDK is experimental: source compatibility within a release only, and any 0.x release can change it.

- Under a warm seed (red, orange, yellow) a few toolkit parts mix the seed's colour into grey and show a warm grey
  where the colour rules want a neutral one: the text view's selection, handles, loupe and dictation pill, and the pill
  slider and slice chart in the middle of a drag. `tools/host/allow.txt` accepts these exact colours, so an app doesn't
  need its own allow line for them. The fix belongs in the toolkit's colours (`ui/textview.c`, `ui/pill.c`).

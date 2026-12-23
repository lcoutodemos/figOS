<h1 align="center">figOS</h1>

<p align="center">
An open-source operating system for ESP32-S3 devices with a round touchscreen.<br>
It runs on two boards, with experimental LILYGO T-Encoder Pro support, and the whole OS also runs in a simulator on your computer.
</p>

<p align="center">
<a href="docs/getting-started.md"><b>Get started</b></a> ·
<a href="docs/tutorial.md"><b>Tutorial</b></a> ·
<a href="docs/apps.md"><b>Write an app</b></a> ·
<a href="docs/components.md"><b>Components</b></a> ·
<a href="AGENTS.md"><b>AGENTS.md</b></a>
</p>

<p align="center">
<img src="docs/images/readme/hero.webp" width="900" alt="The figOS launcher, app list and Notes playing on a round device, with the launcher, notifications, quick settings, dropdowns, tiles and the Clock app around it">
</p>

<br>

figOS gives a round screen a clock face, an app launcher, notifications, quick settings, tiles and Settings. Its
controls, type scale and spring motion follow Wear OS and Material 3. Apps are written in C against one header,
`figos.h`, or installed over USB as WebAssembly without reflashing.

**figOS 0.1 is a developer preview.** It has no updates over the air, no Bluetooth and no notifications from a
phone yet, and the C API can change in any 0.x release. [docs/known-issues.md](docs/known-issues.md) lists the
rest.

## Four swipes from the clock face

<img src="docs/images/readme/swipes.webp" width="240" align="right" alt="The launcher, notifications, tiles and quick settings, one after the other">

Swipe up from the clock face for your apps, right for notifications, left for tiles and down for quick settings.
The top button goes back to the face from anywhere, and the bottom button opens the launcher.

Swipe right from the left edge to go back. Inside an app, a swipe down from the top opens
that app's menu, which comes down from its top bar.

<br clear="right">

## Components made for a round display

<img src="docs/images/readme/components.webp" width="240" align="right" alt="The carousel, twin wheels, thermostat, completing ring, slice chart, mode dial, dot dial and two sliders, one after the other">

figOS has eight controls built for the circle: the carousel, twin wheels, a thermostat, a completing ring, a slice
chart, a mode dial, a dot dial and a pair of sliders. A toolkit of lists, buttons, dialogs, sheets and the
EdgeButton sits under them, and every app shares it.

All of them run on the device in the Sample UI app. [docs/components.md](docs/components.md) says what each one is
for.

<br clear="right">

## Eleven apps to start from

Each reference app is a small, working example of one part of the system. Copy the one closest to your idea, or
start from the template with `bin/figos new app NAME`. [AGENTS.md](AGENTS.md#what-an-app-is) has a table of what
each app shows a developer how to do.

<p align="center">
<img src="docs/images/readme/icons/timer.png" width="52" alt="Timer">
<img src="docs/images/readme/icons/pomodoro.png" width="52" alt="Pomodoro">
<img src="docs/images/readme/icons/tiles.png" width="52" alt="2048">
<img src="docs/images/readme/icons/level.png" width="52" alt="Level">
<img src="docs/images/readme/icons/tiltmaze.png" width="52" alt="Tilt Maze">
<img src="docs/images/readme/icons/weather.png" width="52" alt="Weather">
<img src="docs/images/readme/icons/controller.png" width="52" alt="Controller">
<img src="docs/images/readme/icons/notes.png" width="52" alt="Notes">
<img src="docs/images/readme/icons/playground.png" width="52" alt="Sample UI">
<img src="docs/images/readme/icons/orbit.png" width="52" alt="Orbit">
<img src="docs/images/readme/icons/lamp.png" width="52" alt="Lamp">
<br>
<sub>Timer · Pomodoro · 2048 · Level · Tilt Maze · Weather · Controller · Notes · Sample UI · Orbit · Lamp</sub>
</p>

## Run the whole OS on your computer before you have a board

The simulator is the firmware compiled for macOS or Windows. It runs in a window, where the mouse is your finger, or
headless from a script. A scripted run saves every screen as PNGs, a contact sheet, a film and a GIF, and estimates
each frame's time on the board. [AGENTS.md](AGENTS.md) walks Claude Code and Codex through the same loop.

<p align="center">
<img src="docs/images/readme/contact.webp" width="900" alt="A contact sheet of ten shots from 2048's scripted tour: the board, a new-game dialog, game over and the clock face">
</p>

```bash
git clone https://github.com/lcoutodemos/figOS figos && cd figos
bin/figos doctor              # checks the tools and prints the command for anything missing
bin/figos sim                 # the whole firmware in a window: the mouse is the finger, Up/Down the buttons
bin/figos sim tiles tour      # or a scripted run, headless: shots, a contact sheet, a GIF, the frame budgets
```

Add `--profile crowpanel-1.28` for 240 × 240, or `--profile t-encoder-pro` for the T-Encoder's 390 × 390
AMOLED and clickable rotary crown. On Windows, run the same commands as
`bin\figos …`. Linux builds, but it is mostly untested.

## Connect device apps to your computer over Wi-Fi

figOS Link lets an app on the device talk to a small host program on your computer, such as the Controller's host.
You open Pair in Settings and choose the device on your computer. Both screens show the same six digits. Then you
switch on, app by app, what that computer may reach. From then on they talk directly over your network, with no cloud
service, no account and no phone app.

<p align="center">
<img src="docs/images/readme/link.webp" width="760" alt="Pairing in four screens: the device waiting, the code 123 456, a switch for Timer, and Connected">
</p>

The protocol is in [link/SPEC.md](link/SPEC.md), with host libraries for Node and Python in [link/](link/).

## Boards

<table>
<tr>
<td align="center" width="50%"><img src="docs/images/readme/real-maze.webp" height="320" alt="Video of the Waveshare board held in two hands, tilted to roll the ball through Tilt Maze"></td>
<td align="center" width="50%"><img src="docs/images/readme/real-knob.webp" height="320" alt="Video of the CrowPanel on a desk: a finger turns its knob and the LEDs round its edge light"></td>
</tr>
<tr>
<td valign="top"><b><a href="https://www.waveshare.com/esp32-s3-touch-amoled-1.75c.htm">Waveshare ESP32-S3-Touch-AMOLED-1.75C</a></b>, the 32 MB flash variant<br>
<sub>1.75-inch round AMOLED, 466 × 466, touch. Two buttons, a motion sensor (QMI8658), a speaker, two microphones and a battery gauge (AXP2101).</sub></td>
<td valign="top"><b><a href="https://www.elecrow.com/crowpanel-1-28inch-hmi-esp32-rotary-display-240-240-ips-round-touch-knob-screen.html">Elecrow CrowPanel 1.28" Rotary Display</a></b><br>
<sub>1.28-inch round IPS, 240 × 240, touch. A knob that turns round the screen and presses, and five RGB LEDs round the edge.</sub></td>
</tr>
</table>

**Experimental third target:** [LILYGO T-Encoder Pro](docs/t-encoder-pro.md), a 390 × 390 AMOLED with touch,
16 MB flash, 8 MB PSRAM and a rotary crown (turn, click and hold). Firmware support is not yet verified on hardware;
its buzzer and vibration are not enabled.

The two boards above use an ESP32-S3 with 8 MB of PSRAM. Neither has a real-time clock or a vibration motor. The facts for each
board are in `tools/figos/profiles/`. To install figOS on one, with ESP-IDF 5.5.2:

```bash
bin/figos doctor --board      # checks ESP-IDF
bin/figos-board flash         # auto-selects the 32 MB Waveshare; 16 MB needs --board
bin/figos-board flash --board t-encoder-pro  # or --board crowpanel-1.28
bin/figos-board wifi          # joins a Wi-Fi network over the same cable
```

<sub>The two videos above are footage of the boards running figOS. The device at the top is generated from a
product photo, with real figOS recordings from the simulator on its screen. The other screens on this page are
recordings from the simulator.</sub>

## Documentation

- [Getting started](docs/getting-started.md): prerequisites on macOS, Linux and Windows, the simulator, flashing each
  board, Wi-Fi, the time.
- [Tutorial](docs/tutorial.md): a first C app, checked, run in the simulator and on the CrowPanel; then a WebAssembly
  app installed without reflashing.
- [Writing apps](docs/apps.md): where the API is, the rules `figos check` enforces, the LED API.
- [Components](docs/components.md) and [Patterns](docs/patterns.md): what each component is for, and the rules for putting an app together.
- [Recovery](docs/recovery.md): safe mode, crash quarantine, recovering and reflashing over USB, erasing settings.
- [Known issues](docs/known-issues.md): hardware limits, what is not verified yet, what is not built yet.
- [AGENTS.md](AGENTS.md): the full app API, the toolkit, the rules and the scenario language, for coding agents and
  people.
- [CONTRIBUTING.md](CONTRIBUTING.md) and [SECURITY.md](SECURITY.md).

## What's here

```
components/figos/   the OS: core/ (board, drawing, text, theme, audio, settings, Wi-Fi, console), ui/ (the toolkit),
                    sys/ (the system UI), include/ (the app API: figos.h)
apps/               the reference apps: timer, pomodoro, tiles (2048), level, tiltmaze, weather, controller, notes,
                    playground (Sample UI), lamp (CrowPanel only), orbit
main/               boots figOS with the reference apps
wasm-apps/          installable WebAssembly apps: tally (an example), crash (a deliberately faulty app for tests)
bin/figos           the app tools: doctor, new app, sim, check, install, an MCP server, the web flasher
bin/figos-board     the board over USB: flash, Wi-Fi, settings, screenshots, logs, recovery
tools/host/         the simulator and test harness: the firmware compiled for the computer, scenarios, goldens
tools/wasm/         the WebAssembly app header (figos_app.h) and build script
tools/figos/        the app template and the board profiles
web/                the web flasher (Chrome or Edge; not yet tested against a board)
link/               figOS Link: the device-to-computer protocol (SPEC.md), host libraries, example hosts
```

## Versioning

| What | Now | The promise |
| --- | --- | --- |
| Firmware | 0.1.0 (`components/figos/core/fig_version.h`) | Semantic versioning. In 0.x any release can change behaviour; the release notes say how. An update keeps settings and data unless its notes say otherwise. |
| C SDK | experimental (`FIG_API_MAJOR`, `FIG_API_MINOR` in `figos.h`) | Source compatibility only, and only within a release. Apps are compiled into the firmware; there is no binary interface. |
| WebAssembly app ABI | 1 (`FIG_ABI` in `tools/wasm/figos_app.h`) | The ABI is written into each app's manifest. An install is refused when the module's ABI is not the firmware's. |
| Link wire protocol | 1.0 (`link/SPEC.md`) | Within 1.x, any device and any host work together. |
| Host libraries | 0.1.0 (`link/js`, `link/py`) | Used from this repository, not published. Their API can change in 0.x. |

## Licence and credits

figOS is under the Apache License 2.0 (`LICENSE`). The third-party work in it is listed in `NOTICE`, and the names
figOS uses, its own among them, in `TRADEMARKS.md`.

figOS is not affiliated with, endorsed by or sponsored by Google. Wear OS, Material, Google Sans and Google Sans Flex
are trademarks of Google LLC; they are named here only to describe what figOS is modelled on.

- Google Sans Flex, by Google, under the SIL Open Font License 1.1 (`components/figos/assets/fonts/OFL.txt`,
  `components/figos/assets/fonts/TRADEMARKS.md`). The OS embeds static instances made from it by `tools/fonts/build-fonts.py`.
- Material Symbols icons, by Google, under the Apache License 2.0, taken from Google's Wear OS Material 3 design kit
  and (the weather set and the first wave's icons) from google/material-design-icons, Material Symbols Rounded
  (`components/figos/include/fig_icons.h`, generated from Material Symbols by the maintainers' icon generator; `components/figos/ui/APACHE-2.0.txt`).
- Jetpack Compose and Android, by The Android Open Source Project, under the Apache License 2.0: the springs, the fling
  decay and the velocity tracker in `components/figos/ui/spring.c` follow their algorithms and constants.
- Monocypher, by Loup Vaillant and contributors, under the 2-clause BSD licence or CC0 1.0
  (`components/figos/third_party/monocypher/`): figOS Link's X25519 and ChaCha20-Poly1305.
- Mona Sans and Monaspace Neon, by GitHub, under the SIL Open Font License 1.1 (`components/figos/assets/`, with
  `MonaSans-OFL.txt` and `MonaspaceNeon-OFL.txt`).
- stb_truetype, by Sean Barrett, public domain or MIT (`components/figos/third_party/stb_truetype.h`).
- WAMR (WebAssembly Micro Runtime) 2.4.5, by the Bytecode Alliance and contributors, under the Apache License 2.0
  with LLVM Exceptions (`components/wamr/`): the runtime for installed apps.
- ESP-IDF, by Espressif, and the Waveshare board support package, under the Apache License 2.0 (fetched by the ESP-IDF
  component manager, not included).
- cJSON, by Dave Gamble and contributors, under the MIT License: the board gets it from the ESP-IDF component manager
  (`espressif/cjson`); the host harness carries a copy (`tools/host/third_party/cJSON`, with its LICENSE).
- 2048 (`apps/tiles`): the game and its rules are Gabriele Cirulli's 2048 (github.com/gabrielecirulli/2048, MIT
  License), written again in C for figOS; no code or artwork is copied.
- Weather data (`apps/weather`): Open-Meteo (open-meteo.com), under CC BY 4.0, credited in the app's About. Open-Meteo's
  free API is for non-commercial use (fewer than 10,000 calls a day): a commercial product built on figOS needs its
  commercial plan or another provider. The app calls it every 30 minutes, with no key.
- Date arithmetic in `apps/weather` (days from a civil date): Howard Hinnant's public-domain algorithm.

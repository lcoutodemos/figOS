# Writing apps

figOS has two kinds of app. This page says where each one's API is, what every app must pass, and how to use the
LEDs. [AGENTS.md](../AGENTS.md) is the full reference: every call, the toolkit, the top bar, the scenario language.
[The tutorial](tutorial.md) builds one of each.
[Components](components.md) says when to use each component, and [Patterns](patterns.md) has the rules for empty, loading, error and destructive states.

| | C app | Installed WebAssembly app |
| --- | --- | --- |
| Header | `components/figos/include/figos.h` (it includes the rest of `components/figos/include/`) | `tools/wasm/figos_app.h` (ABI 1) |
| Where it lives | `apps/NAME/`, registered in `main/main.c` | one `.wasm` file, anywhere (`wasm-apps/` in this repository) |
| How it gets on the device | compiled into the firmware: `bin/figos-board flash` | `bin/figos install [--target board] APP.wasm`, no reflash |
| Isolation | none: the same address space as the OS | a sandbox: a fault closes the app, the device keeps running |
| API | everything: the toolkit, lists, dialogs, the top bar, tiles, complications, the store, settings, HTTPS, figOS Link, the motion sensor, the microphone, the knob, the LEDs | drawing, text, icons, an EdgeButton, touch, time, the store, settings, the LEDs; one screen |
| Start | `bin/figos new app NAME` | copy `wasm-apps/tally/tally.c` |
| Examples | `apps/` (Timer, Pomodoro, 2048, Level, Tilt Maze, Weather, Controller, Notes, Sample UI, Lamp, Orbit) | `wasm-apps/tally` |

## The loop

```bash
bin/figos new app NAME                 # apps/NAME from the template, registered for the board
bin/figos sim NAME tour                # its scenario, headless: shots, contact sheet, films, budgets
bin/figos sim NAME                     # a window
bin/figos check NAME                   # lint, static RAM, every scenario against the budgets, the harness tests
```

Add `--profile crowpanel-1.28` to `sim` and `check` for the CrowPanel's 240 × 240 build. Coordinates in apps and
scenarios are always in the 466 × 466 reference space; on the 240 px panel the OS scales them.

For a WebAssembly app:

```bash
tools/wasm/get-wasi-sdk.sh                       # once
tools/wasm/build.sh wasm-apps/NAME/NAME.c        # → wasm-apps/NAME/NAME.wasm
bin/figos install wasm-apps/NAME/NAME.wasm       # into a running simulator (bin/figos sim --headless &)
bin/figos install --target board wasm-apps/NAME/NAME.wasm
bin/figos uninstall NAME
```

An MCP server with the same verbs is `bin/figos mcp` (tools `sim_start`, `command`, `screenshot`, `film`,
`run_scenario`, `check`, `lint`, `sim_stop`).

## What `figos check` refuses

Each of these fails `bin/figos check`. AGENTS.md, "What figos check refuses", gives the fix beside each.

- A colour literal (`fig_hex(0x…)`, `fig_rgb(…)` with numbers, a `fig_color_t` written out). Colours come from
  `fig_theme()` or `fig_field()`.
- Text drawn outside the type roles (`gfx_text…`), or access to the frame buffer, the panel or the board's display
  calls.
- Blocking calls: `vTaskDelay`, `xTaskCreate…`, semaphores, queues, `sleep`, `usleep`. Apps run on the frame loop;
  keep state and compare `fig_now()`.
- A button at the bottom of the screen that isn't an EdgeButton, and an EdgeButton label over 11 characters.
- Top-bar mistakes: two blind buttons, a status with an icon or a tap, a slot that pushes a page, a blind with fewer
  than two rows.
- Over 8 KB of static data (`.data` and `.bss` are internal RAM on the board). Allocate buffers in PSRAM.
- `fig_screen_keep_on(&APP, true)`: pass the condition each frame instead.
- No `scenarios/*.scn`, or a scenario that fails: an `expect`, a frame budget, a layout or colour check, an
  `ESP_LOGE`, a failed allocation, or a frame that differs from a full re-render.

The frame budgets come from a cost model of the board: at most 10 % of frames over two panel refreshes (33.65 ms on the 1.75C; 33.3 ms on a profile with no measured refresh, such as the CrowPanel), no motion under 25 fps, no
frame over 100 ms, and a still screen sends almost nothing (it redraws only when what it shows changes). The layout
checks catch text cut by the round glass, touch targets under 96 px, overlapping text, and drawing outside the box the
OS gave the app. A deliberate exception goes in `apps/NAME/allow.txt` with its reason.

The `smooth` and `no stalls` budgets depend on your computer, on every operating system. The cost model times each
frame's drawing on your computer and scales it by one factor (`draw_scale`), fitted on the maintainers' 14-inch
MacBook Pro. A slower or busy computer can fail a correct app. `FIGOS_HOST_TIMING=warn` prints those budgets as
warnings instead of failures. The board is the real judge: a frame's time there is what counts.

`bin/figos lint NAME` runs the lint alone. Warnings that don't fail the check: `printf`, `malloc`, large static arrays,
double-precision maths, raw `fig_gfx_fill_*` calls, literal spring specs.

Installed WebAssembly apps follow the same rules (colours and type as roles, never block, a still screen sends
nothing); the runtime enforces the time and memory limits: 250 ms and 1.5 million instructions a callback, 256 KB of
memory, an 8 KB stack.

## What the board has

Ask, don't assume: `fig_has(FIG_HW_KNOB)`, `fig_has(FIG_HW_LEDS)`, `fig_has(FIG_HW_IMU)` and the rest
(`components/figos/include/fig_hw.h`). `fig_app_t.needs = FIG_HW_IMU` leaves an app out of a board that can't run it.
A missing part is a normal state: sounds are silent with no speaker, and LED calls do nothing with no LEDs.
On the StopWatch, `FIG_HW_RTC` reports a retained calendar and `FIG_HW_VIBRATION` reports a motor. Use the
normal clock and sound APIs. Notifications and alarms follow the user's Vibration setting independently of volume.
Native apps can also call `fig_vibrate(ms)`. A pulse lasts up to 500 ms, replaces the previous pulse and respects
the setting. Recording suppresses new pulses and `fig_vibrate(0)` stops a running one. In a simulator scenario,
`expect vibrations N` checks the number of pulses requested since boot.

## The knob (`fig_hw.h`)

Lists and every toolkit control take the knob with no app code. A control of the app's own:

- `fig_rotary_offer(ctl, turn)` in the screen's `.step`; the OS calls `turn(ctl, detents)`. Return false at an end:
  the OS shows a bump on the LEDs.
- `fig_rotary_for(d, steps)`: one step a click for a short range (20 steps or fewer), however fast the turn.
- `fig_rotary_level(v)` (0…1) after a turn, and after a tap that changes the value: the gauge on the LEDs.
- The screen's `.rotary(detents)` callback takes the knob for the whole screen.

The knob's press is home. An app gets the turn and the hold (`.on_hold`), not the press.

## The LEDs (`fig_hw.h`)

The CrowPanel's five LEDs sit round the edge, 72° apart. Positions come from `fig_leds_angle(i)`; angles are radians
clockwise from 12 o'clock; colours are `0xRRGGBB`; levels are 0…1.

| Call | What it shows |
| --- | --- |
| `fig_leds_count()` | the number of LEDs (0 without) |
| `fig_leds_begin(&APP)`, then `fig_leds_point(&APP, angle, rgb, level)` and `fig_leds_arc(&APP, angle, half_width, rgb, level)` | this frame's picture, composed by the OS in physical light: a point between two LEDs is shared between them |
| `fig_leds_glide(shown, target, dt)` | an angle that moves the short way round, for a light that follows a value |
| `fig_leds_set(&APP, rgb, n)`, `fig_leds_fill(&APP, rgb, level)` | still colours; `fig_leds_set(&APP, NULL, 0)` gives the LEDs back to the OS |
| `fig_leds_flash(&APP, rgb)` | one short flash |
| `fig_leds_alert(&APP, rgb)`, `fig_leds_alert_end(&APP)` | every LED pulses until the user acts |
| `fig_leds_lamp(&APP, rgb, level, effect)` | a light that stays on with the screen off and over other apps (`apps/lamp`) |

An app that sets its LEDs owns them while one of its screens is on top. The toolkit's controls light the LEDs
themselves while a finger or the knob changes them. Take colours from the theme and convert them (the tutorial's
`hex_of`). Installed apps have `fig_leds_count`, `fig_leds_angle`, `fig_leds_begin`, `fig_leds_point`, `fig_leds_arc`,
`fig_leds_release` and `fig_leds_glide`.

`bin/figos dev leds` (simulator) and the board console's `leds` print what the LEDs were sent. The CrowPanel simulator
draws them round the glass in the window and in every shot's `NAME.leds.png`.

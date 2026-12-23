# AGENTS.md: building apps for figOS

This file is for a coding agent (Claude Code, Codex or another) asked to make or change an app for figOS, the OS in
this repository. figOS runs on round ESP32-S3 boards and looks and moves like Wear OS 6. Its main board is the
Waveshare ESP32-S3-Touch-AMOLED-1.75C (466 × 466 round AMOLED, touch, two buttons). Apps are C, compiled into the
firmware and written against one header, `figos.h` (components/figos/include). An app can also be installed without
reflashing, as WebAssembly in a sandbox ([An installable app](#an-installable-app-webassembly)).

## Rules and tokens at a glance

These rules hold for every app. `bin/figos check NAME` enforces most of them, and [Rules](#rules) lists them all.

1. Colour, type, spacing, shape, size and motion come only from tokens. An app writes no colour literals, no font
   calls, and no spacing, corner radius, stroke width, icon size, state alpha or spring numbers of its own. Numbers
   left in an app are places on the glass (where a hero sits, a ring's radius).
2. Use a toolkit component before drawing your own ([Toolkit](#toolkit-fig_widgetsh-fig_listh-fig_dialogh)). Draw
   custom shapes only for what no component does, and only through the screen's transform.
3. A button at the bottom of the screen is always the one EdgeButton ([Buttons and gestures](#buttons-and-gestures)).
4. The top bar follows one pattern: one blind button, TimeText only in time-related apps, a status only as plain text,
   and nothing in it pushes a page ([The top bar](#the-top-bar-fig_top_barh)).
5. Nothing blocks. An app keeps state and compares `fig_now()` in `.step` or `on_frame`, with no delays, tasks,
   semaphores or sleeps.
6. Every app has `scenarios/tour.scn`, which visits every screen, dialog and motion and has an `expect` after each tap
   that opens something ([Scenarios and device commands](#scenarios-and-device-commands)).
7. An app is done when `bin/figos check NAME` passes and you have looked at its contact sheet.

| Tokens | Names | Header | Section |
| --- | --- | --- | --- |
| Colour roles | `fig_theme()` returns a `fig_theme_t` | `fig_theme.h` (`fig_theme()` is in `fig_nav.h`) | [Colour, type, spacing and motion tokens](#colour-type-spacing-and-motion-tokens) |
| Seed tones and colour fields | `toneField` … `vivid`; `FIG_FIELD_*` with `fig_field()` | `fig_theme.h` | the same |
| The app's seed | `.seed`, one of six shipped seeds; `FIG_SEED_VIVID` | `fig_theme.h` | the same |
| Type roles | `FIG_TYPE_*` | `fig_text.h` | the same |
| Spacing and padding | `FIG_SPACE_XXS` … `FIG_SPACE_XXL`, `FIG_PAD_*` | `fig_theme.h` | the same |
| Corner radius | `FIG_RADIUS_S`, `_M`, `_L`, `FIG_RADIUS_FULL(h)` | `fig_theme.h` | the same |
| Stroke width | `FIG_STROKE_HAIRLINE` … `FIG_STROKE_RING_L`; `fig_divider()` | `fig_theme.h`, `fig_widgets.h` | the same |
| Icon size | `FIG_ICON_SIZE_S`, `_M`, `_L`, `_XL` | `fig_theme.h` | the same |
| State layers and touch targets | `FIG_STATE_PRESSED`, `FIG_STATE_DISABLED`, `FIG_TARGET_MIN` | `fig_theme.h` | the same |
| List geometry | `FIG_ROW_W`, `FIG_LIST_HEADER_W`, `FIG_LIST_HEADER_H`, `FIG_LIST_PAD_TOP`, `FIG_LIST_PAD_BOTTOM` | `fig_list.h` | the same |
| Colour helpers | `fig_color_mix(a, b, t)`, `fig_color_dim(c, k)` | `fig_gfx.h` | the same |
| Motion | `FIG_SPRING_WEAR_*` | `fig_spring.h` | the same |
| Sound | `FIG_SFX_*` | `fig_audio.h` | the same |
| Icons | `FIG_ICON_*` | `fig_icons.h` | [Toolkit](#toolkit-fig_widgetsh-fig_listh-fig_dialogh) |
| Geometry | `FIG_REF_W`, `FIG_REF_H`, `FIG_REF_C`, `FIG_W`, `FIG_H`, `FIG_PI` | `fig_gfx.h` | [Geometry](#geometry) |

Each component's purpose, parts, states and reference app are in [docs/components.md](docs/components.md).
The rules for structure, navigation, empty, loading, error and destructive states are in [docs/patterns.md](docs/patterns.md).

The sections of this file:

- [The simulator and a real board](#the-simulator-and-a-real-board), [The loop](#the-loop),
  [What figos check refuses](#what-figos-check-refuses), [What an app is](#what-an-app-is)
- [The API](#the-api): [the app](#the-app-figosh), [its icon](#the-app-icon-fig_app_iconh),
  [the watch face](#the-watch-face-fig_faceh), [the top bar](#the-top-bar-fig_top_barh),
  [the app menu](#the-app-menu-fig_menuh), [tiles](#tiles-fig_tile_t),
  [the device's parts and its knob](#what-the-device-has-its-knob-and-its-lights-fig_hwh),
  [the lights](#the-lights-fig_hwh), [the IMU](#the-imu-service-fig_imuh), [HTTPS](#the-https-client-fig_httph),
  [the place](#the-place-fig_placeh), [the microphone](#permissions-and-the-microphone-fig_permh),
  [an app's data](#an-apps-data-fig_storeh), [the text view](#the-text-view-fig_textviewh),
  [buttons and gestures](#buttons-and-gestures), [screens and navigation](#screens-and-navigation-fig_navh),
  [the toolkit](#toolkit-fig_widgetsh-fig_listh-fig_dialogh), [the pill slider](#the-pill-slider-fig_pillh),
  [the circular controls](#the-circular-controls-fig_circularh), [sensors](#sensors),
  [tokens](#colour-type-spacing-and-motion-tokens), [geometry](#geometry)
- [Rules](#rules), [Scenarios and device commands](#scenarios-and-device-commands)
- [The component catalogue](docs/components.md) and [the pattern rules](docs/patterns.md), in docs/
- [Give your app a computer side (figOS Link)](#give-your-app-a-computer-side-figos-link),
  [An installable app (WebAssembly)](#an-installable-app-webassembly)
- [What the simulator doesn't do yet](#what-the-simulator-doesnt-do-yet), [The board](#the-board),
  [figOS inside another project](#figos-inside-another-project)

No workflows run in this repository. Test on your own computer (`make test`, `bin/figos check`) before you push, as
[CONTRIBUTING.md](CONTRIBUTING.md) describes. There are no published releases yet: `tools/board/make-release.py` builds
one from your own build.

For people, `docs/` has the setup per operating system and board (docs/getting-started.md), a first app from start to
finish (docs/tutorial.md), the app rules in short (docs/apps.md), recovery (docs/recovery.md) and the known issues
(docs/known-issues.md).

## The simulator and a real board

You do not need the board. The simulator runs the whole OS on macOS or Windows, in a window or headless. It builds on
Linux, where it is mostly untested (docs/known-issues.md). It shows you every screen as PNGs, films and GIFs, with a
cost model that says whether each frame would be smooth on the board.

**When a board is plugged in, look at the real device too.** The same verbs work on it, and the simulator can't show
everything the board does:

```bash
bin/figos dev --target board open timer               # any verb below; input, then look, no hands
bin/figos dev --target board shot after-open          # → ok /…/after-open.png: what was sent to the panel, as a simulator shot
bin/figos dev --target board down 233 300             # a finger held down…
bin/figos dev --target board shot held                # …and a shot under it
bin/figos dev --target board up
bin/figos dev --target board sweep vol 233 400 233 80 12     # a finger across a slider: 13 shots on one sheet (bugs at some values)
bin/figos dev --target board sweep st --states "open timer|tap 233 300;wait 1"   # or a list of states
bin/figos dev --target board film anim 12 2 --do "swipe up"  # every 2nd send to the panel during a motion, with its times
bin/figos dev --target board compare p6-pills__disc-100      # the screen against a golden: a diff image and a score
bin/figos-board stale out                             # on a still screen: pixels the panel kept that a fresh frame wouldn't have
```

The same in MCP: `screenshot`, `film`, `sweep`, `compare` with `target: "board"` (they return images). `sweep` and `compare`
work on the simulator too. A board shot shows what the firmware **sent** to the panel, which can differ from what the
glass shows (design/os/device-capture.md). `shot fb` draws a fresh frame for the shot, so it hides retained-frame bugs.
When a person sees something a shot doesn't, believe them. Another agent or process may own the board, so start it only
when you are told it's free.

## The loop

```bash
bin/figos new app NAME                 # apps/NAME from the template (a focus timer: list, buttons, dialogs, springs)
bin/figos sim NAME tour                # headless: run scenarios/tour.scn, print the contact sheet, films, GIF, budgets
bin/figos sim NAME                     # a window (the user's): mouse = finger, Up/Down = buttons, Esc quits
                                       #   (--ppi N: the glass at its true size; --finger, --glass, --pace, --full)
bin/figos sim NAME --headless &        # or no window, driven by you (its socket: one per checkout, $TMPDIR/figos-HASH.sock;
                                       #   Windows: %TEMP%\figos-HASH.sock, a file holding a localhost TCP port):
bin/figos dev tap 233 200              #   the same commands as a scenario line (below); replies "ok …" or "err …"
bin/figos dev shot after-tap           #   → ok /…/after-tap.png (open it to look)
bin/figos dev quit
bin/figos check NAME --quick           # lint + static RAM + every scenario against the budgets (about a minute or less)
bin/figos check NAME                   # the same + the host harness's tests (about 6–7 minutes on a MacBook Pro)
```

Run these from the repository root. Paths printed by the tools are absolute; open the PNGs and look at them. Every
change to an app goes edit → `bin/figos sim NAME tour` → look at `contact.png` and the films → fix → repeat. Use
`bin/figos check NAME --quick` in that loop, and finish with the full `bin/figos check NAME` passing before a pull request.

An MCP server with the same verbs: `bin/figos mcp` (tools `sim_start`, `command`, `screenshot`, `film`,
`run_scenario`, `check`, `lint`, `sim_stop`; screenshots come back as images).

## What figos check refuses

Read this before writing the app. Each of these fails `figos check`, from `bin/figos`'s lint (comments are skipped) or its run of the app. The fix is
beside each.

| Refused | Fix |
| --- | --- |
| An EdgeButton label over 11 characters (a literal in `fig_edge_button`, `fig_list_footer`, or returned by an `.edge_action` or a tile's `button`) | A label of one or two words ("Done", "Start"), or the icon alone |
| A button at the bottom of the screen that isn't an EdgeButton: `fig_rrect` or `fig_button_draw` 140 px wide or more whose bottom reaches y 416 | The screen's `.edge_action` + `.edge_tap`, a list's `fig_list_footer`, or `fig_edge_button` (Buttons and gestures, below) |
| `FIG_SLOT_ACTION` in a top bar (it is gone), or two `FIG_SLOT_BLIND`s | One `FIG_SLOT_BLIND`; its blind holds every choice and, last, Settings |
| A blind with fewer than two rows | Two rows or more (Settings counts as one: `.settings_menu`), or a tool blind (`.tool = &TOOL`) |
| A top bar's status with an icon or a tap; a slot with `.page`; a blind's `.settings = &…` (a pushed page) | A status is plain text with `.icon = -1`; Settings is `.settings_menu = &SETTINGS_M`, a submenu in the blind |
| Over 8 KB of `.data`/`.bss` in the app (internal RAM on the board) | A static pointer, the buffer allocated in `on_start`: `#include "esp_heap_caps.h"`, `p = heap_caps_calloc(n, sizeof *p, MALLOC_CAP_SPIRAM)`, and handle NULL (`apps/tiles`) |
| No `scenarios/*.scn` | `scenarios/tour.scn`, visiting every screen, dialog and motion, with an `expect` after each tap that opens something |
| A scenario that fails: an `expect`, a budget, a layout or colour check, an `ESP_LOGE`, a failed allocation, or a frame that differs from the full re-render | The message names the line and writes a PNG of the screen ([Rules](#rules)) |
| `vTaskDelay`, `xTaskCreate…`, `xSemaphoreTake`, `xQueueReceive`, `sleep`, `usleep` | Keep state and compare `fig_now()` in `.step` or `on_frame`; `fig_wake_at` for a time with the screen off |
| A colour literal: `fig_hex(0x…)`, `fig_rgb(…)` with numbers, `(fig_color_t){ 0.5, … }` | A role from `fig_theme()` (or `fig_field()`); the app picks its `.seed` |
| `gfx_text…`, `gfx_rgb`, `gfx_begin`/`gfx_end`/`gfx_invalidate`, `esp_lcd_…`, `board_init`/`board_lcd…` | `fig_text*` with a `FIG_TYPE_*` role; draw only in `.draw` through `f` and `a` |
| `fig_screen_keep_on(&APP, true)` | `fig_screen_keep_on(&APP, measuring)` every frame, with the condition |
| A `smooth`, `no stalls` or `idle` line in `allow.txt` with `*` for the screen (`smooth \| * \| *`) | Make the screen fast enough first ([Rules](#rules), 9). If a screen really can't be, one line for that screen, named exactly as its `.name`, with the board's numbers as the reason: `smooth \| timer \| *  # …`. Without a board, give the cost model's numbers and say so: `# 19.8 fps, 72 of 361 frames slow (cost model only)` |

Reported as warnings, which don't fail the check but should be fixed: `printf` (use `ESP_LOGI(TAG, …)`); `malloc`,
`calloc`, `realloc` (use `heap_caps_malloc(n, MALLOC_CAP_SPIRAM)`); a non-const static array of 2,048 elements or more
(allocate it in PSRAM); double maths (`sin`, `sqrt` …: use `sinf`, `sqrtf`); `fig_gfx_fill_*`, which ignores the
transform (use `fig_rrect`, `fig_circle`); a full-screen fill; a literal spring spec (use `FIG_SPRING_WEAR_*`); a number
where a shape or size token belongs: the radius of `fig_rrect` (`FIG_RADIUS_*`), the size of `fig_icon` (`FIG_ICON_SIZE_*`),
the width of `fig_gfx_arc` (`FIG_STROKE_*`), the pads of `fig_list_reset` (`FIG_LIST_PAD_TOP`, `FIG_LIST_PAD_BOTTOM`)
and a pressed layer's `* 0.1f` (`FIG_STATE_PRESSED`). A radius or pad of 0 is allowed.
`bin/figos lint NAME` runs the lint alone.

## What an app is

```
apps/NAME/
  NAME.c, NAME.h        the app: its screens and its fig_app_t NAME_APP
  figos.json            { "id", "name", "symbol": "NAME_APP", "seed": "0xRRGGBB" }
  CMakeLists.txt        idf_component_register(SRCS "NAME.c" INCLUDE_DIRS "." REQUIRES figos)
  scenarios/*.scn       scripted runs: tour.scn visits every screen, dialog and motion (figos check runs them all)
```

`figos new app NAME` makes it and registers it for the board: `#include "NAME.h"` and `fig_app_register(&NAME_APP)`
in `main/main.c`, `NAME` in `REQUIRES` in `main/CMakeLists.txt`. For a throwaway app use `--no-register` (only the
simulator knows it), and delete the folder when done, because the board's build compiles every folder in `apps/`.

The new app is a copy of the template, a focus timer. Its `scenarios/finish.scn` plays the template's own flow (a
Break runs out, the notification, Clear). Delete it, or rewrite it, once your app does something else. `figos check`
runs every scenario, and this one taps where the template's buttons were. The colour seed is written twice, as `seed`
in `figos.json` and as `.seed` in `NAME.c`. The OS reads `.seed`, and no tool compares the two, so change both
together (`--seed 0xRRGGBB` sets both when the app is made).

Reference apps:

- `apps/timer/timer.c` shows the clock tools. Timer, Stopwatch and Alarm are three pages of one screen, with round
  buttons. The Timer's presets sit on the carousel, centred on the glass. The middle circle sets the timer, and it runs
  on the Timer page. Custom, the last circle, is the dot dial. The user lets go on a length, and the timer runs for that length.
  The Alarm page sets the alarm on the twin wheels, with its repeat in the status line. A tap on that line opens the top
  bar's blind from a hidden capsule, so TimeText stays centred. The app sets `fig_wake_at` for whichever comes first,
  and has two complication providers and a tile.
- The template, `tools/figos/template/__name__.c`, has two screens, a list, dialogs, springs and a notification.
- The apps in this table:

| App | Shows how to |
| --- | --- |
| `apps/pomodoro` | a timer that lives on the face: a dial drawn with `fig_gfx_fill_poly`, two complication providers, an ongoing activity, a tile, the phase as the top bar's blind button with TimeText beside it, its blind (full: more rows than fit, its handle kept), Settings as a submenu (each length a submenu of values), notifications, an escalating sound (`fig_sfx_gain`), a console command for scenarios |
| `apps/tiles` (2048) | a game: `FIG_SWIPE_CONTENT` plus vertical drags, springs for slides and pops, a board drawn only from state, the score as the top bar's status (no clock), an AlertDialog on the top button, an EdgeButton that exists only in one state, state kept in the settings, buffers in PSRAM |
| `apps/level` | the IMU service, started and stopped with its screen; a deadband so a still reading sends nothing; hold to freeze; calibration from the app menu (the top bar: the mode as its one button, no clock; its blind with its handle; the zero set apart); the reading drawn on the cross pad (`fig_pad_t` driven by the app, `FIG_FIELD_PAD`: a cream field, orange lines and dot, the reading in the field's orange when level) |
| `apps/tiltmaze` | a game on the IMU service: tilt physics with collisions and substeps, a maze generated per level (the same each time, so best times mean something), a screen's moving part (`.draw_moving` + `.moving_box`: 60 fps on the board, only the ball's box sent), the top bar's blind (Restart and Calibrate as action rows, the difficulty as radio rows), an EdgeButton in one state, `imu inject` in its scenario |
| `apps/controller` | figOS Link (`fig_link.h`): a deck the host app on the Mac sends, requests with a 2.5 s deadline and outcome unknown on timeout, a confirm before dangerous actions, every Link state as its own screen (no host, not allowed, connecting, not connected), the top bar's one button built from state ("Studio Mac" or "No Mac"), its blind: the deck's parts, the Mac (a submenu with two or more), or Pair a Mac; Settings (Reload the deck, the last press), `link …` scenario words |
| `apps/notes` | the text view (`fig_textview.h`): a note opened full and edited (cursor, selection, handles, loupe, undo, delete, dictation into it), edits batched to the Mac as `note/edit` ops, dictation as a `note/dictate` file answered by `note/dictated`; figOS Link L2: durable messages and files kept on flash until the Mac's host has them, requests (`note/list`, `note/get` in chunks); the microphone through the permission service and voice activity (`fig_mic_speech`: a silent clip isn't kept); the top bar: one button, "Quick note", a **tool blind** (its blind is the recording; every way up saves, × deletes with Undo); the top button also starts a Quick note; Settings as the list's last row, pushed; a note made on the Mac read only |
| `apps/playground` (Sample UI) | every component figOS ships, each live on its own page, in the Timer's colours (`.seed = 0xFACD35`, no fields): Circular (the eight controls), Sliders (the pill family, the rim slider, the split card), Layers (the EdgeButton and its stacked form, list rows, sections with a footer, the top bar and its blind with a submenu and a fact, a tool blind, the slide-up sheet, the AlertDialog and its own-buttons form, the confirmation, a notification, the talk bar, Link's status), Basics (colour, type, motion, curved text, app icons, the text view read and edited, the indicators, the stepper, the small controls); `console playground PAGE` opens any page |
| `apps/lamp` | the CrowPanel's own (`.needs = FIG_HW_LEDS`): the knob as the main input (`.rotary`: round a ring of hues on the rim, a level, an effect), the knob's hold for the next mode, `fig_leds_lamp` (a light the OS keeps and animates with the screen off), state in the settings |
| `apps/orbit` | a game for a dial and a tap: a paddle turned round the rim by the knob (`.rotary`, `fig_rotary_raw`); without a knob and with an IMU the board is the dial (the paddle fixed at the bottom, the playfield turned by gravity's angle and the gyro); else a finger dragged round the rim, a tap to slow time, the balls as the screen's moving part (`.draw_moving`: only their boxes sent), an attract mode that plays itself before a round, the paddle on the LEDs as an arc of light (`fig_leds_arc`), a gem's pulse and a lost ball's red one (`fig_leds_flash`) |
| `apps/weather` | the HTTPS client and the place: a JSON API, refresh and backoff, stale data shown as "--" (`valid_until`), a scenario that plays the network (`http reply`), a tile, a complication; one reading and a forecast row (calm, no ring); the top bar: the place as its one button, no clock; its blind: the places, then Settings (a switch, an action, a fact) |

## The API

The API below covers what an app uses most. The headers in `components/figos/include` are the complete reference, and
they declare more public functions than this file describes. Include `figos.h`, and nothing else from the OS: it
brings the whole app API, the headers in `components/figos/include`.
What isn't there is the OS's own: an app can't include the board, the raw frame or the system's settings. Every public
name starts with `fig_` or `FIG_`.

**This API is experimental.** The C SDK is 0.1. The promise is source compatibility within a release, and no more: a later
figOS may change or remove anything, and says so here. There is no binary compatibility: apps are compiled into the
firmware with it. (Link's wire protocol is a separate promise: link/SPEC.md §8.)

**The app's life.** An app is resident. `on_start` runs once at boot, after the services, and the app is never stopped
or unloaded: its statics, its Link registration, its HTTP callbacks and its `on_frame` all outlive its screens. There is
no "app closed" callback. A screen has `.enter` (pushed) and no leave: a screen going away is the app noticing it, in
`on_frame` or `.step`, with `fig_nav_showing` or `fig_nav_on_stack`; `on_lock` says the screen turned off. Keep what must
survive a restart in the store; statics are lost on a restart. The OS holds up to 32 apps in all, built-in and
installed, and at most 16 of them installed. This repository's `main/` registers 11. `fig_app_register` returns an
error for a duplicate, a bad id or one app too many, and the OS shows that error at boot. Apps run in one address space
with the OS. Ids organise storage and routing, and they are no security boundary between native apps.

### The app (`figos.h`)

```c
const fig_app_t NAME_APP = {
    .id = "name", .name = "Name",        // id: the scenario's `open name`; name: the app list
    .icon = FIG_ICON_PLAY,                   // an OS icon (or -1 and .draw_icon)
    .seed = 0xD97757,                    // its accent: its screens get the shipped scheme nearest this seed (below)
    .on_start = NULL,                    // once at boot, after the services
    .on_frame = on_frame,                // every frame, whatever shows (timers, background work); keep it cheap.
                                         // With the screen off only for an ongoing activity (once a
                                         // second) and at the time asked for with fig_wake_at (below)
    .on_open = on_open,                  // from the app list or a notification: fig_nav_push(&HOME, FIG_ENTER_PUSH)
    .on_hold = NULL,                     // bool on_hold(int event): the top button held 360 ms (FIG_HOLD_DOWN) and let go
                                         // (FIG_HOLD_UP) while one of its screens is on top; true when it takes it
    .on_top_press = NULL,                // bool on_top_press(void): the top button pressed while one of its screens
                                         // is on top; true when it takes it (not taken: the OS goes to the face)
    .on_lock = NULL,                     // void on_lock(void): the screen locked; stop what mustn't go on unseen
    .badge = NULL,                       // int badge(void): a count on its launcher icon (0: none)
    .progress = NULL,                    // float progress(void): a ring on its launcher icon, 0…1 (< 0: none)
    .tile = NULL,                        // const fig_tile_t *: its tile, a page right of the watch face (below)
    .complications = NULL,               // its complication providers, NULL-terminated (below)
    .hero = NULL,                        // a live element of its own on the Companion face (below)
    .face_screen = NULL,                 // the screen it shows when the user makes it the watch face (below)
    .icon_image = &NAME_ICON,            // its icon artwork (below); .icon stays as the fallback glyph
    .quick_settings = false,             // quick settings over its screens (only those with no blind); false:
                                         // the pull down from the top is its own (the top bar's blind, or the screen's drag)
};
```

### The app icon (`fig_app_icon.h`)

An app's icon is a full-bleed disc with artwork on it, in the look of the Pixel Device launcher's Material 3 Expressive
product icons: two or three tones of a hue in overlapping, sometimes translucent planes, soft gradients, a bold rounded
glyph on 60–70 % of the disc; the disc near-white, or saturated with a white or dark glyph. No specular highlights,
sphere shading or drop shadows. `design/round-shell/icons/README.md` describes the look and the reference apps' set.
Draw it as an SVG (192 × 192):

```xml
<circle id="disc" cx="96" cy="96" r="96" fill="#RRGGBB"/>   <!-- the OS draws it: one flat colour -->
…anything: paths, linear/radial gradients, opacity, an <image href="relative.png">…   <!-- the colour form -->
```

(the flat form instead: `<g id="glyph" fill="#…">` and an optional `<g id="accent" fill="#…">`, two flat masks), put it in
`design/round-shell/icons/NAME.svg` (outline any text first: `usvg --use-font-file FONT in.svg out.svg`; keep
gradients vertical where you can: the blit is cheapest along rows that repeat), and make it:

```bash
python3 tools/gen-app-icons.py NAME --svg design/round-shell/icons/NAME.svg --out apps/NAME/NAME_icon.c --symbol NAME_ICON
```

(resvg: `brew install resvg`; Windows: MSYS2's, `bin/figos doctor`). **Two forms:** `NAME.svg` is drawn on every panel, so make it
flat (solid fills: it is what a small, low-density panel such as the CrowPanel's 240 px shows); a detailed form beside it,
`NAME.hd.svg` (glass planes, gradients), is used on panels 400 px and wider. The tool finds it and writes both into the one
`.c` under `#if FIG_W >= 400`; each board compiles only its own. Keep the same picture, palette and flat disc in both. The colour form's output is the art over the disc's colour as 8-bit indices into one
palette (≤ 256 colours, index 0 the disc) at 128, 92, 66, 48 and 36 px, cropped to the art, const in flash, 11–19 KB an
app; the flat form's is two A8 masks. Add it to the app's `CMakeLists.txt` SRCS and set `.icon_image = &NAME_ICON`
(`extern const fig_app_icon_t NAME_ICON;`). The OS draws the disc with its analytic antialiased circle at the exact
fractional size and centre, and the art resampled bilinearly from the smallest made size at or above it, at the exact
fractional offset: smooth edges while the icon scales and moves. It draws it in the launcher's grid (scaled and
dimmed on its sphere) and list, the notification card and list, the app's tile title, Settings › Apps, the ongoing
chip (when the activity has no icon of its own) and an "App shortcut" complication it adds for every app with artwork
(`<id>.app`, SMALL_IMAGE, a tap opens the app). Draw it yourself with `fig_app_icon(f, a, &APP, cx, cy, d)`. The
script isn't executable, so call it through `python3`. `python3 tools/gen-app-icons.py` with no arguments remakes
every reference app's icon and Settings'. `make test` runs `--check`, which fails when one of those outputs is older
than its SVG or the bitmaps it draws.

### The watch face (`fig_face.h`)

This section covers complications, the hero, the ongoing activity and the app as the face. The OS has four faces (Modular, the default; Bold; Companion, offered only when an app has a hero; Card) and draws
every value itself, in the face's style, in the slot the user chose (long-press the face: the picker; Edit: the
slots; a slot: its provider list). An app *provides* typed data; it never draws on a face (design/os/face-model.md).

```c
static bool left_get(fig_comp_type_t type, fig_comp_data_t *d)   // d arrives zeroed (icon −1); false: NO_DATA ("--")
{
    if (!set) { d->type = FIG_COMP_EMPTY; return true; }         // nothing to show: the slot disappears
    d->icon = FIG_ICON_HOURGLASS; d->min = 0; d->max = total; d->value = left;
    d->count_to = endsAt;                // a countdown: the face writes "4:32" / "1h15" and the value each second
    // or d->text (≤ 7 visible characters: shorten numbers yourself: 99+, 12.3k, 1h15; fig_comp_time(d->text, s));
    // d->valid_until = lastWord + 120: past it the face shows "--", never an old value; d->on_tap + d->tap_ctx
    return true;
}
static const fig_comp_provider_t NAME_LEFT = { .id = "name.left",
    .name = "Time left", .types = FIG_COMP_T(FIG_COMP_RANGED_VALUE) | FIG_COMP_T(FIG_COMP_SHORT_TEXT), .get = left_get };
static const fig_comp_provider_t *const NAME_COMPS[] = { &NAME_LEFT, NULL };
// when the data changes: fig_comp_changed("name.left")  (a countdown needs no call each second)
```

Types: SHORT_TEXT (text, icon or `draw_image`, optional title), RANGED_VALUE (value/min/max, text, icon; a 300° ring in
circles), SMALL_IMAGE, LONG_TEXT, NO_DATA, EMPTY. The face shows the first type in the slot's order that the provider
gives; the renderers always fit (the size steps down, then an ellipsis). Examples: `apps/timer` (`timer.left`, a
countdown) and `stopwatch.time` (a count-up), the OS's `sys.battery`.

- **Ongoing activity** (a running task, a chip with a ring at 6 o'clock on every face that doesn't already show the
  app): `h = fig_ongoing_start(&NAME_APP, &(fig_ongoing_t){ .icon = FIG_ICON_…,
  .progress = 0.4f /* < 0: a turning arc */ })`, `fig_ongoing_update(h, p, NULL)`, `fig_ongoing_end(h)` (a stale
  handle does nothing; progress is kept in ½° steps).
- **Hero** (`fig_face_hero_t`: `draw(f, a, x, y, w, h)` inside its clipped 196 × 146 box, `caption(&tint)`,
  `animating()`; a still hero is drawn once: say `fig_comp_changed("<app>.hero")` when its look changes).
- **The app as the watch face**: `.face_screen = &MAIN`; the user turns it on in Settings › Apps › the app › Use as
  face, or picks it in the face picker; the app may ask with `fig_face_app_request(&APP, on_answer)` (the OS asks
  once, with an AlertDialog). Its screen becomes the root: home, the top button from an app and the launcher's back go
  there. `fig_face_app()` says which app is the face. The app's face takes every touch (a long press on it is the
  app's, not the picker), so the OS keeps two ways back to the picker that the app can't take: the power
  menu's **Change face** (hold the bottom button) and **Settings › Face** (it shows the current face). Both go home
  and open the picker on the app's entry; put away without a choice (the top button, a swipe right, a tap off the
  face), the app stays the face; a watch face picked (or edited) there replaces it. Settings › Apps › the app › Use as
  face turns it off. Scenario: `tools/host/scenarios/p3-face-escape.scn`.

### The top bar (`fig_top_bar.h`)

The top bar is the row of things an app puts on the top arc of its screen, where TimeText is. It takes no rows from the
content. Every app follows one pattern with no exceptions, set out in full in design/round-shell/top-bar-pattern.md.
**Pomodoro's bar is the reference.**

- **Two axes.** Vertical is the top bar's layer: what opens from it comes down as a blind and goes back up. Horizontal
  is the navigation stack: pages are pushed from the screen's content and leave with a swipe right. **The top bar never
  pushes a page.**
- **The clock shows only in time-related apps** (Timer with its Stopwatch, and Pomodoro). An app screen has no
  TimeText unless it opts in (`.time = true`, and a `FIG_SLOT_TIME` in its bar); Notes, Controller, Weather, Level,
  Tilt Maze and 2048 show none. The system's screens (face, launcher, notifications, tiles, Settings, quick
  settings) keep it, and an app's screen that is the watch face gets it from the OS.
- **One blind button.** The button is the capsule with an icon or avatar and a label. It has **no chevron**, because
  the capsule itself shows it can be tapped. Its label is the current choice ("Focus", "San Francisco", "Studio Mac")
  or the app's state when there is nothing to choose ("No Mac", "figOS"). Its blind holds everything: the choices and,
  last and set apart, Settings. There is no "⋯" button.

| Kind | Looks like | A tap | Example |
| --- | --- | --- | --- |
| `FIG_SLOT_BLIND` | the capsule (surfaceContainerHigh): icon or avatar, label; **one per app** | its `.menu` comes down as the blind, grown out of it (a pull down from it or the top band too) | `{ .kind = FIG_SLOT_BLIND, .icon = FIG_ICON_LOCATION, .label = place, .menu = &PLACES }` |
| `FIG_SLOT_TIME` | TimeText, beside the button on its right: **time-related apps only** | nothing | `{ .kind = FIG_SLOT_TIME }` (Pomodoro) |
| `FIG_SLOT_STATUS` | **plain curved text**, onSurfaceVariant (`.tone`: tertiary "needs you", error): never a capsule, **never an icon** | nothing | `{ .kind = FIG_SLOT_STATUS, .icon = -1, .label = "Offline" }` (rare: a state read at a glance) |

The button is centred on 12 o'clock; in a time-related app TimeText sits beside it, and when the clock would run past
±62° the pair slides left (the button's left tip within ±56°), and only past that is the label cut with an ellipsis. The button's target is
its band grown inward to 96 px from the glass and to ≥ 96 px along the rim. An icon-only button carries `.a11y`. A count
badge (`.count`) follows the label.

```c
static const fig_top_bar_t *bar(void)                   // built each call, from state
{
    static fig_top_bar_t b;
    b = (fig_top_bar_t){ .n = 1, .slot = {      // (a time app adds { .kind = FIG_SLOT_TIME })
        { .kind = FIG_SLOT_BLIND, .icon = macs ? FIG_ICON_LAPTOP : FIG_ICON_LAPTOP_OFF, .label = macs ? mac : "No Mac", .menu = &BLIND } } };
    return &b;
}
static const fig_screen_t MAIN = { …, .top_bar = bar };  // the OS draws, presses, opens it and places TimeText
```

**The blind** grows out of its button (from a side slot the capsule first runs along the rim to 12 o'clock), the
screen behind dimmed to 35 %, the other slots and TimeText faded. Its height (`.height`): `FIG_BLIND_FIT` (0: as tall
as its rows plus the 44 px handle strip; past y `FIG_BLIND_FIT_CAP` (372) the whole screen), `FIG_BLIND_FULL` (the whole
screen), or a cap in px (more rows scroll inside). **Every blind keeps its handle at every height**, full included: the
handle sits in the strip at its bottom edge and its list stops above it. It goes back up with a swipe up from the
handle, or from anywhere once its list can't scroll further up; back (it folds upward, never sideways); a tap below
it; the top button; the bottom button's press (the launcher).

Its rows are the menu's (`fig_menu.h`), one kind each (`fig_menu_item_t.kind`):

| Row | A tap | Example |
| --- | --- | --- |
| `FIG_MENU_CHOICE` (radio) | picks; its check shows 250 ms, then the blind folds (in a submenu: goes back up a level) | a place, a phase, "25 min" |
| `FIG_MENU_SWITCH` (`.on`) | toggles in place; the blind stays | Fahrenheit, Spoken replies |
| `FIG_MENU_ACTION` | the blind folds, then `.pick` runs | Reload the deck, Calibrate |
| `FIG_MENU_SUBMENU` (`.submenu`; `.sub` its value) | its rows replace these within the same blind, "‹ Back" at the top (a swipe right: back up a level) | Focus › its values |
| `FIG_MENU_INFO` | nothing: a fact, drawn without a container | "Where notes go: Apple Notes › figOS" |

`.apart` sets a row 16 px apart. **Settings** is `fig_menu_t.settings_menu = &SETTINGS_M` (a menu): the blind's last
row, set apart, a submenu. A blind's rows always fit the glass's chord at their y (never cut by it). A setting that truly
needs a whole screen is opened from the app's content (a row or a button there), never from the top bar.

```c
static void set_item(int i, fig_menu_item_t *o)        // Settings: a submenu of the phase blind (apps/pomodoro)
{
    if (i == 0) { o->label = "Focus"; o->sub = "25 min"; o->kind = FIG_MENU_SUBMENU; o->submenu = &FOCUS_VALUES; }
    else { o->label = "Start next on its own"; o->kind = FIG_MENU_SWITCH; o->on = autoNext; o->apart = true; }
}
static const fig_menu_t SETTINGS_M = { .app = &APP, .title = "Settings",
                                       .count = set_count, .item = set_item, .pick = set_pick };
static const fig_menu_t PHASES = { …, .settings_menu = &SETTINGS_M };
```

**`figos check` fails** (logged when the bar is built, and the lint for constant cases): two blind buttons, a status
with an icon (a status is never a capsule or an icon), a status that is a target, a slot or a blind's Settings that pushes a
page, a blind whose cap leaves no room for its handle, a blind with fewer than two rows (a declared tool blind excepted).

**A tool blind**: the blind holds one live tool instead of rows (Notes'
Quick note: the recording). It still grows out of its capsule, keeps its handle and goes back up the same ways; its
label is the action. `fig_menu_t.tool = &TOOL`, no rows:

```c
static const fig_blind_tool_t TOOL = { .height = 404 /* its bottom edge */,
    .opened = start,       // it committed to coming down (a tap; a pull past its threshold): start the tool
    .closed = finish,      // every way up, once (✓, a swipe up, a tap below, back, the top button): Notes saves here;
                           // its × sets "drop it" and calls fig_menu_close()
    .draw = draw, .draw_moving = level, .moving_box = level_box,   // screen px; the moving part alone is sent while it's still
    .press = press, .tap = tap };
static const fig_menu_t QUICK = { .app = &APP, .title = "Quick note", .tool = &TOOL };
// the bar: { .kind = FIG_SLOT_BLIND, .icon = FIG_ICON_MIC, .label = "Quick note", .menu = &QUICK }; open it yourself
// (the top button, a permission answered): fig_top_bar_open(bar(), 0)
```

The app's Settings then live at the end of its main list, set apart, pushed from the content.

**The pull down from the top inside an app is the app's**: from the blind button or anywhere else in the
top band (not a status), its blind; otherwise the screen's own drag. Quick
settings come down over an app's screen only when the app sets `fig_app_t.quick_settings = true` and the screen has no
blind. `.hidden` (0…1) fades the bar, and TimeText comes back with it (Timer's Alarm page keeps its capsule hidden). A `.raw` screen gets the
drawing, TimeText and the pulls, and does its own taps: `fig_top_bar_hit(b, x, y)` (the slot, −1),
`fig_top_bar_open(b, slot)`, `fig_top_bar_pressed(slot)`. By hand on another layer: `fig_top_bar(f, a, b,
pressed_slot)`.

**Every list row is one target** (radio, switch, check and action rows alike): `fig_list_hit` returns the row, the
pressed layer covers it, there is no hit test for the control alone. `FIG_TRAIL_RADIO_OFF/ON` draw Wear's RadioButton
(the selected row `FIG_BTN_TONAL`). Two controls in one row are not allowed.

### The app menu (`fig_menu.h`)

An app's own choices and its settings, away from what its screen does (never in a slide-up sheet, never in a list's
footer of its content), as the blind of its top bar's button: `static const fig_menu_t MENU = { .app, .title, .count,
.item, .pick, .settings_menu }` (items: `.label`, `.sub`, `.icon` or `.draw_avatar`; the current one `.checked`).
`fig_menu_close()` folds it, `fig_menu_up()` says one is open.

### Tiles (`fig_tile_t`)

A swipe left on the face pages through the tiles (one per app that has one, in the order apps register). The OS draws
Wear's primary tile layout around yours: the title slot (your icon and the title, under TimeText) and the bottom
EdgeButton (Small); you draw the main slot (y 110…340) in your colours.

```c
static void tile_draw(const fig_xf_t *f, float a) { /* state only: an unchanged tile sends nothing */ }
static const char *tile_button(int *icon) { *icon = running ? FIG_ICON_PAUSE : FIG_ICON_PLAY; return running ? "Pause" : "Start"; }
static const fig_tile_t NAME_TILE = { .title = NULL /* the app's name */,
    .draw = tile_draw, .tap = tile_tap /* NULL: on_open */, .button = tile_button /* NULL: none */,
    .on_button = start_pause /* NULL: on_open, grown out of the button */ };
```

A tap that opens the app: `fig_nav_open_from(x, y, r)` first, so it grows out of what was tapped (`apps/timer/timer.c`).

### What the device has, its knob and its lights (`fig_hw.h`)

design/os/crowpanel.md has the CrowPanel's details; docs/t-encoder-pro.md covers the experimental LILYGO target.
figOS runs on the Waveshare 1.75C (466 px AMOLED, two buttons, motion sensor, speaker, mics, battery) and
the Elecrow CrowPanel 1.28" (240 px IPS, a **knob** that is also its one button, **five LEDs** under the glass, and none
of the rest). A missing part is a normal state: `fig_has(FIG_HW_IMU | FIG_HW_MIC …)` says what's there, and
`fig_app_t.needs = FIG_HW_IMU` leaves an app out where it can't work (Level, Tilt Maze and Notes on the CrowPanel; Lamp needs
the LEDs, so it exists only there). Sounds are silent with no speaker (the LEDs and the screen are the feedback);
quick settings, Settings and the power menu show what the board has
(Lights and Lock instead of Volume and Mute; no battery; Lock instead of Turn off).

The experimental T-Encoder Pro has a 390 px AMOLED, touch and a crown (rotate, click, hold), with no separate
bottom button or LEDs. `--profile t-encoder-pro` / `make SIZE=390` selects its simulator. The same 466 reference
coordinates are scaled to 390 px. Its buzzer and vibration are not enabled, and hardware bring-up is unverified.

**The knob** (Wear's rotary input). One detent is one step when turned slowly; a fast turn accelerates (from 8
detents a second, up to 5 steps a detent; a pause or a change of direction starts again; setting `knob.accel` 0 off, 2
eager), so `turn(ctl, n)` and `.rotary(n)` get n of any size: clamp at the ends. A short range (20 steps or fewer: stops,
levels, modes) takes one step a click however fast: `fig_rotary_for(d, steps)` (the toolkit's controls do). Who gets a turn, first to last: a dialog (taken, nothing
happens), an open blind (its rows), the screen's `.rotary(detents)` (true: used; false: an end, a bump on the lights;
the OS's `fig__rotary_pass` lets the face's picker hand it on), the control in focus (the last touched), the screen's
list, the only control on the screen. Lists and every toolkit control (pill, rim slider, carousel, dot dial, twin
wheels, mode dial, thermostat, ring, slices) offer themselves as they step: no app code needed. A control of an app's
own: `fig_rotary_offer(ctl, turn)` in its screen's `.step`, `fig_rotary_focus(ctl)` on its press, `fig_rotary_level(v)`
(0…1) after a turn, and after a tap that changes it, for the gauge on the lights (Sample UI's stepper). The system's screens: the launcher moves a focus ring app to app (its
name under it) and the knob's press opens it; on the face it pages as a Galaxy Watch's bezel (clockwise the tiles,
anticlockwise the notifications, whose cards it then moves through); in quick settings it sets brightness.

**The knob's press is home** on a board whose one button is the knob (as a Wear crown): an app gets its turn and its
hold (`.on_hold`, 360 ms), not its press. Held 0.8 s without an app taking the hold: the power menu. The CrowPanel's
BOOT button, on its back, is the bottom button (the launcher; held: the power menu). With the screen off a turn, a press
or a touch turns it on and is used up.

On the T-Encoder, GPIO0 is both BOOT and the crown click, never a second OS input. Click in an app goes Home,
on the face opens the launcher, and in the launcher selects the focused app. Hold reaches the power menu when
untaken; this is its physical route to that menu.

**The lights** belong to the OS: a light round the ring at the knob's place (a gauge from 8 o'clock over the top to
4 o'clock), the gauge filled when the turn drives a value (a finger changing a toolkit control or scrolling a list
gives the same light: The lights, below), a light moving one light round per detent the way the knob
turned when there is no place, a bump at an end, one soft pulse in its app's colour for a notification while the screen is
on, one still, very dim light at 6 o'clock while notifications wait with the screen off, and nothing else: quiet is off, every light pulsing while an alarm rings (`FIG_SFX_ALARM`: with no
speaker this is how the device rings). Settings › Lights (Off, Low, Medium, High; setting `leds`). An app in front may
show its own colours (`fig_leds_set`, `fig_leds_fill`), light round the ring (`fig_leds_point`, `fig_leds_arc`: below), flash (`fig_leds_flash`), alert until the user acts
(`fig_leds_alert` / `_end`), or keep a light on with the screen off and while other apps are in front
(`fig_leds_lamp(app, rgb, level, FIG_LEDS_STEADY|BREATHE|CANDLE|RAINBOW|COMET)`: the OS animates it; `apps/lamp`).

Scenario words: `knob +N|-N [S]`, `knob press|hold [S]|down|up`; `leds` (what they were sent, as the board's console),
`leds on|off` (on by default: shots also write NAME.leds.png with the lights glowing round the glass), `expect leds lit N|dark`. The 240 simulator is the CrowPanel (`make SIZE=240`, profile
`crowpanel-1.28`); its window turns the knob with the mouse wheel or `[` `]`, presses it with `\` or Enter. On the board:
`in knob +N|press|hold|down|up`, `knob` (the encoder's raw count), `leds` (what they show).

### The lights (`fig_hw.h`)

design/os/leds.md describes the lights in full. The CrowPanel's five LEDs sit **round the edge**, 72° apart (light 0 at 108°, then anticlockwise), not in a row.
Anything that moves on them is a place on the ring; let the OS compose it:

```c
static float shown;                                        // the angle the light is at now (radians clockwise from 12)
static void step(float dt)
{
    shown = fig_leds_glide(shown, target, dt);             // glides the short way round (~70 ms), never jumps a click
    fig_leds_begin(&APP);                                  // this frame's picture: all dark, the app's own
    fig_leds_arc(&APP, shown, 0.42f, rgb, 1);              // an object with a width (Orbit's paddle)
    fig_leds_point(&APP, mark, red, 0.6f);                 // a point (a mark); rgb 0xRRGGBB, level 0…1
}
```

- **Compose in physical light.** The OS sends v^2.2: crossfading two lights' values dips in the middle. Points and arcs
  are added as light and encoded once, so a point between two lights gives off what one light does and its middle
  moves evenly. Leave this maths to the OS and don't do it in the app. `fig_leds_set`'s values are
  perceptual: for still colours.
- **Positions come from `fig_leds_angle(i)`**, never from an index order or a guess.
- **An app that sets its lights owns them** while one of its screens is on top: no knob light or lamp under or over
  them, only flashes and alarms. `fig_leds_set(&APP, NULL, 0)` lets go.
- **Keep the screen on while a light test runs** (`fig_screen_keep_on(&APP, testing)`): with it off the levels change.
- **The toolkit's components light themselves** (design/os/leds.md section 8, the table): a finger dragging a slider,
  a dial or a wheel fills the gauge, a finger scrolling a list, a carousel, a mode dial or a pager is a point on it,
  exactly as the knob turning them does, and only while it changes (gone ~1.5 s after); taps, toggles, buttons and
  dialogs light nothing. No code in the app. A control of an app's own: `fig_rotary_level(v)` after a tap that changes
  it, as after a turn.
- **Check it**: `leds` (board console, or `bin/figos dev leds`) reads back what was sent; a channel's sum over the five
  is the total light. Lamp's colour ring (the knob in Colour, or a finger round the ring) moves an arc round the five
  (`fig_leds_arc`) and hands back to the lamp 0.8 s after; Orbit's `orbit pad DEG` holds its paddle's arc at an angle;
  Sample UI's `lights` scenario shows every component's light mid-change and at rest. The simulator
  (`--profile crowpanel-1.28`) draws the five round the glass in the window, `NAME.leds.png` and the contact sheet,
  from the values sent. Installed apps: `fig_leds_begin`, `_point`, `_arc`, `_release` in `figos_app.h`.

### The IMU service (`fig_imu.h`)

The QMI8658's acceleration (g) and rotation (°/s) in the screen's axes (Android's: x to 3 o'clock, y to 12, z out of
the glass; face up on a table reads az ≈ +1), at the rate an app asks for, through its own one-pole low-pass. The sensor
is powered only while some app has it started, so start it when the screen that needs it shows and stop it when it
doesn't (and in `on_lock`): `apps/level` checks `fig_nav_top() == &MAIN && !fig_locked()` in `on_frame`.

```c
int h = fig_imu_start(&NAME_APP, 30 /* readings a second, 1…60 */, 2 /* low-pass cutoff, Hz; 0: none */);   // −1: no sensor
fig_imu_t m; if (fig_imu_get(h, &m)) { /* m.ax m.ay m.az (g), m.gx m.gy m.gz (°/s), m.t */ }
fig_imu_tilt(&m, &pitch, &roll);         // degrees: 12 o'clock up +, 3 o'clock up +
fig_imu_stop(h);
```

Readings are taken on the frame loop (about 60 a second on the board, 30 in the simulator; a higher rate is clamped).
To test on a board on a desk, the console's `imu inject X Y Z` (screen axes, g), `imu inject circle G PERIOD` (a tilt
of G whose low side goes round the dial once every PERIOD s) and `imu inject off` stand in for the chip.
Live sensor noise changes every frame: quantise what you draw, or keep a deadband (Level moves its reading only past
0.15°), or the screen never rests. The console's `imu` prints a reading; the setting `imu.axes` (e.g. `+x+y+z`)
remaps the chip's axes for another board. In the simulator: `accel X Y Z` (screen axes, g), `tilt G`, `shake`.

### The HTTPS client (`fig_http.h`)

Requests over TLS (the ESP-IDF certificate bundle) with a timeout, the answer parsed as JSON (cJSON), handed to a callback
on the frame loop. Nothing blocks: one OS network task runs requests in turn (up to four wait), its stack and the answers
(64 KB at most) in PSRAM.

```c
static void got(const fig_http_result_t *r, void *ctx)
{
    if (r->error) { /* FIG_ERR_OFFLINE, _NETWORK, _TIMEOUT (outcome unknown), _TOO_BIG, _NO_MEM: keep the old data, try later */ return; }
    if (r->status != 200 || !r->json) return;
    const cJSON *cur = cJSON_GetObjectItem(r->json, "current");    // #include "cJSON.h"
    // r->json and r->body are freed when this returns: copy what you keep
}
int id = fig_http_get("https://api.example.com/…", 15000, got, NULL);   // < 0: FIG_ERR_BUSY (four waiting), _ARG, _TOO_BIG, _NO_MEM
fig_http_header_t h[] = { { "Authorization", "Bearer …" } };            // telling a server something:
fig_http_request(&(fig_http_request_t){ .method = "POST", .url = "https://…", .headers = h, .nheaders = 1,
                                        .body = json, .len = n }, got, NULL);   // Content-Type: application/json unless you say
fig_http_cancel(id); fig_http_pending(id); fig_http_online();
```

Limits: URL 383 bytes, 8 headers of 256 bytes, a body of 16 KB (`FIG_HTTP_*`). All of it is copied, and none of it is
logged. A key compiled into firmware can be read by anyone holding the device. Without Wi-Fi the callback still comes, with
`.error` `FIG_ERR_OFFLINE`. After `FIG_ERR_TIMEOUT` the server may have acted: don't repeat an action on your own. Data
from the network goes stale: give complications `valid_until` and show "--" past it, never an old value as if it were now
(`apps/weather`). In scenario runs the network is the scenario's (below: `http reply`); `figos sim --net` uses the real
one.

### The place (`fig_place.h`)

Where the device is, for apps that need a location (no GPS): `fig_place_get(&p)` (`p.name`, `p.lat`, `p.lon`), a short
built-in city list (`fig_place_count`, `fig_place_at`, `fig_place_index`: −1 for a place set by coordinates),
`fig_place_set`, and `fig_place_version()` that bumps on any change. Offer the list in your app menu (Weather does);
any coordinates: `bin/figos-board set place.lat 37.77`, `place.lon -122.42`, `place.name Home`.

### Permissions and the microphone (`fig_perm.h`)

An app that records asks once; the system shows its own dialog in the app's colours ("Allow Notes to use the
microphone?"), remembers the answer where apps can't write it, and lets the user change it in Settings › Apps › the app.

```c
if (fig_permission(&APP, FIG_PERM_MIC) != FIG_PERM_ALLOWED) fig_permission_request(&APP, FIG_PERM_MIC, answered, NULL);
else if (fig_mic_start(&APP)) { … }                 // false: not allowed, not in front, the screen locked, busy
const int16_t *pcm = fig_mic_stop(&APP, &n);        // 16 kHz mono, ≤ 30 s, PSRAM, valid until the next start
fig_mic_live(); fig_mic_level(); fig_mic_seconds();
if (!fig_mic_speech()) { /* voice activity: the clip just stopped has no speech in it: drop it */ }
```

The mic records only while one of the app's screens is on top with the screen on: otherwise the system stops it and
throws the samples away. While it records the system draws the live-mic indicator (a green capsule at 12 o'clock) over
everything. Apps record only through this service and never call the OS's `audio_rec_*`. In a scenario, the first
`fig_mic_start` brings the dialog: tap its ✓ at `305 357`. On the board, the console's `mic inject` makes every recording a built-in
spoken phrase (3 s) until `mic inject off`; in the simulator, `FIGOS_SIM_MIC_WAV=clip.wav` (16 kHz mono PCM).

### An app's data (`fig_store.h`)

Keys and values per app on flash, written in transactions that survive a power cut at any moment (design/os/foundation.md
"Storage"). Keys are per app; your app has a quota (`fig_app_t.store_quota`, 256 KB if 0).

```c
int n; char buf[64];
if (fig_store_get(&APP, "best", buf, sizeof buf, &n) == FIG_OK) { … }          // FIG_ERR_NOT_FOUND: no such key; _TOO_BIG: over cap
fig_store_put(&APP, "best", &best, sizeof best);                               // one change: its own transaction
fig_store_txn_t *t = fig_store_begin(&APP);                                    // several: all or none
fig_store_txn_put(t, "board", board, sizeof board); fig_store_txn_delete(t, "undo");
fig_err_t e = fig_store_commit(t);   // FIG_OK once it's on flash; else nothing of it was written: FIG_ERR_QUOTA,
                                     // FIG_ERR_FULL (the device's storage), FIG_ERR_ARG, FIG_ERR_IO (safe mode, no storage)
if (fig_store_version(&APP) < 2) { /* migrate in one commit with fig_store_txn_version(t, 2) */ }
fig_store_keys(&APP, "game.", each, ctx); fig_store_used(&APP); fig_store_clear(&APP);
```

Keys 1–31 bytes, a value ≤ 3,968 bytes (split bigger data over keys), a transaction ≤ 16 changes and 16 KB. Call it on
the frame loop (callbacks, `on_start`, `on_frame`), not every frame: a commit writes flash (~0.6 ms a 256-byte page).
Settings (`fig_settings_get/set`) stay for small preferences; the store is for your data. Reset app data (Settings › System)
clears every app's.

### The text view (`fig_textview.h`)

Text you read and edit on the round glass, a toolkit component like the list: the app owns the text's meaning, the OS
lays it out, draws it and reads every gesture on it (design/round-shell/notes.md; `apps/notes` uses it).

```c
static fig_textview_t *tv;                                   // fig_textview_alloc(&APP): PSRAM, ≤ FIG_TEXT_MAX (16 KB) of UTF-8
tv->editable = true; tv->title_first_line = true; tv->meta = "Mon 10:02";
tv->on_change = changed;   // (tv, const fig_text_op_t *op): op->del bytes at op->at became op->n bytes of op->ins
tv->on_mic = mic;          // FIG_TV_MIC_START (held 160 ms, or tapped), _STOP (let go / tapped again), _CANCEL (slid onto ×)
tv->on_readonly_tap = ro;  // a tap on a read-only view ("Edit it on your Mac")
fig_textview_set(tv, text, len);
static fig_screen_t NOTE = { …, .raw = r, .step = s, .draw = d, .draw_moving = m, .moving_box = b };   // not const:
//   raw: fig_textview_touch(tv, on, x, y, t); step: fig_textview_step(tv, dt), NOTE.swipe = fig_textview_swipe(tv);
//   draw: fig_textview_draw(tv, f, a); m/b: fig_textview_draw_moving / _moving_box (the blinking cursor, the pill)
fig_textview_insert(tv, s, n); fig_textview_delete_back(tv); fig_textview_undo(tv);         // each an undo step (32 deep)
fig_textview_pending(tv, id);                       // dictation: a pill at the cursor (or after the selection: its words
fig_textview_pending_wait(tv, id, NULL);            //   dim, struck through); the level, then three dots (or a label)
fig_textview_context(tv, before, 201, after, 121);  // the words around it, for the Mac to clean the dictation to fit
fig_textview_resolve(tv, id, words, n);             // in (spaces fixed around it), tinted 1.6 s, the cursor after; or _unpend
```

What it does: lines wrap at spaces in a fixed column (the title, the first paragraph, centred and wrapped to the glass);
lines near the glass shrink and fade, never reflow; a tap puts the cursor at the nearer edge of the word; double-tap or
hold selects the word; teardrop handles (96 px targets, the grab offset kept; extending snaps to words, coming back goes
letter by letter) with a 1.6× loupe once a handle moves; undo · mic · delete only with a cursor or a selection, put
away by any scroll; auto-scroll keeps the cursor above the tools; only the left edge goes back while editing. The pure
parts (UTF-8, graphemes, words, delete, the diff of two texts) are `fig_text_edit.h`, tested by `figos-host
textview-test` in `make test`. Scenario words: `text tap|hold WORD|WORD#N|AT [S]`, `text handle caret|start|end DX DY
[S]` (a drag), `text grab caret|start|end DX DY` (the finger left down: `shot`, then `up`), `text where WORD`; the board's
console: `text where WORD`, `text handle caret` print the point for `in tap X Y`.

### Buttons and gestures

This is the current contract. design/round-shell/nav-model.md, section 1, has the reasoning behind it.

| Input | What it does | Owner |
| --- | --- | --- |
| Top button press | over the power menu, quick settings or a dialog: puts it away (goes no further); else the screen's `.top_press`, else the app's `.on_top_press`; not taken: in an app → the watch face; on the face (and its notifications / tiles) → the launcher; on the launcher → the face | the app, then the OS |
| Top button hold (360 ms) | the screen's `.top_hold`, else the app's `.on_hold`; not taken: nothing | the app |
| Bottom button, one press | the launcher, 250 ms after the release (the wait for a second press), from everywhere (closes dialogs; back from it is the face, not your app) | the OS |
| Bottom button, two presses | lock (screen off): a second press within 250 ms of the first's release turns the screen off; the launcher never shows | the OS |
| Bottom button hold (500 ms) | the power menu (Change face, Restart, Turn off, Cancel): Change face is the way out that always works (home and the face picker, also when an app is the face) | the OS |
| Swipe down from the top edge (top 56 px), within 55° of vertical | on the face (its notifications, tiles) and the launcher: quick settings; while open they take touch and the buttons. **In an app's screen it is the app's**: its top bar's blind (from a blind button, or from the band when the bar has exactly one blind), else the screen's own drag; quick settings only if the app opts in (`fig_app_t.quick_settings`) and the screen has no blind | the OS's screens: the OS; apps: the app |
| Swipe right from the left edge band (32 px in from the round edge) | back, on every screen with somewhere to go back to | the OS, always |
| Swipe left to right elsewhere | back under `.swipe = FIG_SWIPE_BACK` (the default), except from where your `.swipe_claim` says it's yours (a slider in a row); yours under `FIG_SWIPE_CONTENT` (a pager, a map, a character you drag) | the OS by default |
| Swipe up | the screen's own `.drag` (the OS gives the slide-up sheet for it, below); on the face: the launcher | the app |
| On the face: swipe right / left | the notifications list / the tiles (pages of the home, with a page indicator) | the OS |
| Any single press (either button) or tap while locked | turns the screen on, on the watch face (as Wear after the screen locks; the face's wake motion; dialogs and menus put away, your screens gone from the stack); that press or tap does nothing else | the OS |

**How a drag is read** (one recogniser for every screen; design/round-shell/nav-model.md §4): past the 16 px slop the
OS first decides whether the gesture is its own. Its own gestures are the top edge's pull down (the app's blind, or quick
settings where they may come), quick settings' own close (a stroke up anywhere on them) and the left edge's back. Then the axis
locks when one component is 1.4× the other (between, it waits to 32 px; a finger that landed on the rim always waits
to 32 px), and a horizontal lock to the right is back under `FIG_SWIPE_BACK`. Everything else is your screen's: its
`.drag` gets `FIG_DRAG_BEGIN` with the axis, and keeps the finger until it lifts (no axis switch). Your screen never sees a
gesture the OS took; a `.raw` screen sees samples while the OS hasn't decided, then `raw(false)` with
`fig_nav_raw_cancel()` true when it takes one. A cancel (the screen locked) springs back and never commits.

**A button at the bottom of the screen is always an EdgeButton** (the bowl concentric with the glass), never a pill
or rectangle clipped by the edge. Use, in this order:
1. the screen's bottom action: `.edge_action = my_edge` (returns the label, sets `*icon` and `*tonal`; NULL: none now)
   and `.edge_tap = my_tap`. The OS draws it (Small, 112 px) through the screen's transform, presses and hit-tests
   it, and makes the click (`apps/pomodoro`, `apps/tiles`, the template's session screen);
2. a list's action at its end: `fig_list_footer(L, icon, "Label", tonal)` before `fig_list_reset`. The list reveals
   it as an EdgeButton at its end; `fig_list_hit` returns `FIG_LIST_FOOTER` for it (the notifications' "Clear all",
   the template's "Clear", an app menu's "Settings");
3. by hand, only for something those can't do: `fig_edge_button(f, a, h, icon, "Label", tonal, pressed)` with
   `fig_edge_button_hit(h, x, y)` (the same outline, grown 12 px), or `fig_edge_button_stacked` (the launcher's).
**Its content** (Wear's EdgeButton rules, `fig_edge_layout`): an icon alone (64 px), or a short label alone
(labelMedium, one line), or the icon (48 px), FIG_SPACE_S and the label only when the three fit the content window
(Compose's: the bowl's side padding + 20 dp, inset by its corner radius: 189 px for Small, about 11 characters). The OS
drops the icon when the pair doesn't fit; a label that doesn't fit alone is cut with an ellipsis and logged as an
error, and the lint fails a label literal over 11 characters. Pick one form per button and keep it in every state (a
Start/Pause/Resume button: labels alone, since "Resume" and its icon don't fit together).
The bowl keeps its shape under every transform (push, sheet, page, dialog) and state. A wide pill whose bottom reaches
the last 50 px of a screen at rest is logged as an error at run time (so `figos check` fails), and the lint fails a
wide `fig_rrect`/`fig_button_draw` written there. A list's ordinary last row needn't be an EdgeButton; its action is.

There is no back button: back is the swipe, and one bottom press always reaches the launcher. A screen with horizontal
content uses `FIG_SWIPE_CONTENT` and still gets the left edge's back. The top button is yours only while one of your
screens is on top (and nothing covers it): there is no talking or acting "from anywhere".

**With the screen off** the frame loop sleeps (design/os/power.md): the CPU slows down and sleeps between
interrupts, Wi-Fi is in modem sleep, and a button, a touch or an event (Link, the HTTPS client) wakes the loop. Your
`on_frame` doesn't run then, unless you have an ongoing activity (once a second) or asked for a time:
`fig_wake_at(&APP, t)` (fig_now seconds: a timer's end, an alarm's next ring; one per app, a later call replaces it, it's
used up when on_frame runs at or after it; `apps/timer`, `apps/pomodoro`). `on_lock` still comes first: stop what
mustn't go on unseen. Link's and the HTTPS client's callbacks still run while it's off. Never poll in a loop of your own.

**The screen goes off by itself**: after the user's Settings › Display › Screen off after (10 s, 15 s by
default as on Wear, 30 s, 1 min, 5 min) with no touch or press, dimming to 40 % for its last 3 s (a touch puts it
back), then locking as two bottom presses do. Not while a finger is down, a button is held, the mic records, a spoken
reply plays or the gesture tour shows. When your app needs the screen to stay on, say so every frame with the
condition: `fig_screen_keep_on(&APP, measuring)`; it counts only while one of your screens is on top, and the OS turns
the screen off anyway 10 minutes after the last touch or press (logged). The lint fails a constant `true`. The
reference apps: Level while measuring, Tilt Maze while its game shows, Notes while a note is open, recording or
dictating, Timer for its last 10 s, Pomodoro for its last 10 s and while it rings, the Controller while its deck shows.
Scenarios run with the timer off unless they pick a length (`tools/host/scenarios/p4-screen-off.scn`).

Also: `fig_now()` (seconds since boot, the frame loop's clock), `fig_notify(app, title, text, on_tap, ctx)` (a card
that slides down for 4 s; the strings are copied; the last 20 are kept in the notifications list, a swipe right on the
face, so `ctx` must stay valid: prefer `fig_notify_with(app, title, text, on_tap, data, n)`, which copies up to 32
bytes and hands `on_tap` the copy; opened from the list, `fig_nav_depth() == 1`: push your screen), the watch face's API (above), `fig_app_foreground()`.

### Screens and navigation (`fig_nav.h`)

```c
static const fig_screen_t HOME = {
    .name = "name",                      // shows in figos dev info and the budgets' report
    .app = &NAME_APP,                    // its colours and buttons
    .time = false,                       // TimeText: only in time-related apps (Timer, Pomodoro); the default is none
    .enter = home_enter,                 // pushed (build lists here)
    .step = home_step,                   // each frame while visible (springs, lists): dt seconds
    .draw = home_draw,                   // void draw(const fig_xf_t *f, float a): everything, through f, at alpha a
    .press = home_press,                 // a finger down/up (pressed state layers)
    .tap = home_tap,                     // a tap (x, y in screen px)
    .drag = home_drag,                   // a drag past the slop (lists take vertical ones)
    .top_press = NULL,                   // bool top_press(void): the top button pressed while it's on top (true: taken)
    .top_hold = NULL,                    // bool top_hold(int event): held 360 ms / let go (true: taken)
    .ctx = NULL,                         // the screen's own pointer: fig_nav_current()->ctx in shared callbacks
    .edge_action = home_edge,            // const char *edge(int *icon, bool *tonal): its bottom action's label (NULL:
    .edge_tap = home_edge_tap,           //   none now), drawn by the OS as the EdgeButton; void edge_tap(void)
    .swipe = FIG_SWIPE_BACK,             // or FIG_SWIPE_CONTENT: left-to-right swipes are its own (the left edge's
                                         //   back stays)
    .top_bar = bar_now,                  // const fig_top_bar_t *bar(void): its top bar (above), drawn, pressed and opened by the OS
    .draw_moving = ball_draw,            // a small part that moves every frame, over .draw, and its box:
    .moving_box = ball_box,              //   bool box(int b[4]); only that box is redrawn and sent (below)
    .swipe_claim = claim,                // bool claim(float x, float y): true when a horizontal drag from there is the
                                         //   screen's, not back: a slider in a row, a dial (the pill slider, below)
    .field = 0,                          // a colour field (FIG_FIELD_*, below): the glass filled under .draw, the top
                                         //   bar's capsule in the field's tone; 0: black
};
fig_nav_push(&HOME, FIG_ENTER_PUSH);             // or FIG_ENTER_SHEET (from the top), FIG_ENTER_RISE (from the bottom)
fig_nav_back(); fig_nav_home() /* the face */; fig_nav_launcher(); fig_nav_jump(NULL);  fig_nav_showing(&HOME); fig_nav_top();
fig_nav_open_from(cx, cy, r);                // the next push grows out of that circle and swipes back into it (the launcher)
fig_nav_current();                           // the screen whose callback runs now (one set of callbacks for several screens)
fig_nav_gesture(x0, y0, dx, dy);             // a .raw screen's drag past its slop: the OS's decision now (it reads its own
                                         // gestures first anyway); true when the OS took it
```

Draw **only** through `f` and `a`: transitions scale, slide and fade your screen by handing you a transform. The
toolkit's calls all take `f` and `a`. For raw shapes use `FIG_X(f, x)`, `FIG_Y(f, y)` and multiply sizes by `f->k`
(`fig_gfx_arc` in the template). The OS reads the buttons' system roles, the top edge, the left edge and the
left-to-right swipe itself (above); don't. A `.raw` screen sees every sample and reads its own gestures, except those
the OS takes (it is told by `raw(false)` + `fig_nav_raw_cancel()`).

**A small moving part over a still screen** (a ball over a maze, a cursor over a map): put the still part in
`.draw` and the moving one in `.draw_moving` (drawn over it, same `f` and `a`), and give its box with
`.moving_box(int box[4])` (screen px at rest, everything it may touch; false: nothing now). While the screen is on top
and still and nothing else changed (the OS hashes the frame without the moving part), the OS redraws and sends only that
box and the last frame's: Tilt Maze's ball rolls at 59.5 fps sending ~1k px a frame, where redrawing the maze would
send ~140k. Anything else that changes (TimeText's minute, a press, a dialog, a transition) gets a whole frame.
`figos check` compares every scenario frame by frame with a full re-render.
**Several moving parts far apart** (a ball at the rim and a score in the middle): `.moving_boxes = boxes` with
`int boxes(int b[][4], int max)` (up to `FIG_MOVING_MAX`) instead of `.moving_box`; each box (and last frame's) is
redrawn under its own clip in one frame and sent on its own, near ones merged, at most 3 a frame. Orbit, at 466: 32 →
48 frames a second.

**Unchanged frames aren't drawn.** At rest the OS draws a frame first as a probe (each drawing call only hashes what it
would draw) and skips it when it equals what the panel shows: nothing is drawn or sent. So draw must be a function of
your state: don't count frames or advance animations in `draw` (do it in `step` or `on_frame`, which run every frame),
and expect `draw` to be called twice in a frame that changes after a rest.

### Toolkit (`fig_widgets.h`, `fig_list.h`, `fig_dialog.h`)

| Wear component | figOS call |
| --- | --- |
| ListHeader / ListSubHeader | `fig_list_header(f, a, "Title", w / 2, 32)`, `fig_list_subheader(f, a, "Today", 28, 32)` |
| Button (icon, label, secondary label, check/switch) | `fig_button_t b = { .icon, .label, .sub, .kind = FIG_BTN_FILLED/TONAL/CONTAINER, .trailing = FIG_TRAIL_* }`; `fig_button_height(&b, 414)`; `fig_button_draw(f, a, &b, x, y, w, h, r, 1, pressed)` |
| TransformingLazyColumn (chord mode) | `fig_list_t *L = fig_list_alloc();` set `L->n`, `L->h[i]`, `L->w[i]` (`FIG_ROW_W` for buttons), `L->r0[i]` (`FIG_RADIUS_L` for buttons), `L->draw`; `fig_list_reset(L, FIG_LIST_PAD_TOP, FIG_LIST_PAD_BOTTOM, false)`; forward `fig_list_step / _draw / _press / _hit / _drag` from the screen |
| EdgeButton | the screen's `.edge_action` / `.edge_tap`; a list's `fig_list_footer(L, icon, "Label", tonal)` (hit: `FIG_LIST_FOOTER`); by hand `fig_edge_button(f, a, h, icon, "Label", tonal, pressed)`, `fig_edge_button_hit(h, x, y)` |
| CompactButton | `fig_compact_button(f, a, x, y, icon, "Label", outlined, pressed)` |
| SwitchButton's switch, Slider, Stepper | `fig_switch`, `fig_slider` + `fig_slider_hit`, `fig_stepper` + `fig_stepper_hit` (an earlier style; a new slider uses the pill, below) |
| Pill slider, rim slider, split card | `fig_pill_t`, `fig_rim_slider_t`, `fig_split` (`fig_pill.h`; below) |
| Carousel, dot dial, twin wheels, mode dial, thermostat, completing ring, slice chart, cross pad | `fig_carousel_t`, `fig_dot_dial_t`, `fig_wheels_t`, `fig_mode_dial_t`, `fig_thermo_t`, `fig_ring_t`, `fig_slices_t`, `fig_pad_t` (`fig_circular.h`; below) |
| ScrollIndicator, PageIndicator, LevelIndicator | `fig_scroll_indicator`, `fig_page_indicator`, `fig_level_indicator` (lists draw their own) |
| LoadingIndicator (`fig_loading.h`) | every wait over about 0.5 s whose length isn't known: `fig_loading(f, a, cx, cy, FIG_LOADING_S/M/L, contained)` in `.draw_moving` only (never in `.draw`), `.moving_box` returning `fig_loading_box(cx, cy, size, b)`; words beside it say what it waits for ("Joining Home"), never "Loading"; contained in place of an icon's disc; a Link status screen: `fig_link_status_moving` / `fig_link_status_box` |
| AlertDialog | `fig_alert_open(&(fig_alert_t){ .app = &NAME_APP, .icon = FIG_ICON_CLOSE, .title = "…", .text = "…", .on_confirm = yes, .on_dismiss = no })` |
| ConfirmationDialog | `fig_confirm_show(true, "Done", &NAME_APP)` (replaces an open alert; 4 s or a tap) |
| Close an app's alert unanswered | `fig_alert_put_away()` (its `.on_swiped` runs, as a swipe would) |
| AlertDialog with its own buttons | `.dismiss_only = true` (× alone, centred), `.draw_content` + `.on_content_tap(x, y, ctx)`; `fig_alert_pressed(&x, &y)` for the pressed state (the power menu, `sys/power.c`) |
| Slide-up sheet (`fig_sheet.h`) | host screen: `fig_sheet_handle(f, a)` in draw, `fig_sheet_handle_hit` + `fig_sheet_open(&SHEET)` in tap, `return fig_sheet_host_drag(&SHEET, phase, axis, dx, dy)` in drag (raw: `fig_sheet_pull`); the sheet: a list screen with `return fig_sheet_drag(&SHEET, L, phase, axis, dy)` (a pull down at its top puts it away); its top handle: `fig_sheet_top_handle(f, a)` in draw, `fig_sheet_press` in press, `if (fig_sheet_tap(&SHEET, x, y)) return;` in tap (a drag from it closes from any scroll position, a tap closes), `L->clip_top = FIG_SHEET_CLIP` (rows cut under it) |
| Talk bar (`fig_talkbar.h`) | `static fig_talkbar_t bar;` `fig_talkbar_begin/end`, `fig_talkbar_step(&bar, dt)`, `fig_talkbar_draw(&bar, f, a, fig_theme(), voice, t)`, `fig_talkbar_slide(&bar, dx)`, `fig_talkbar_cancel_armed`, `fig_talkbar_hit_cancel` (a bar shown while the user speaks: × cancels, ✓ sends; Sample UI's Layers page) |
| TimeText | only in time-related apps (Timer, Pomodoro): automatic with `.time = true` (in a screen's top bar: where its `FIG_SLOT_TIME` is, or none without one); `.lead` is a callback `const char *lead(void)` (a short status before the time), `.time_alpha` a callback `float time_alpha(void)` (fade it, e.g. under the screen's own dialog) |
| ScrollAway (TimeText leaves as content scrolls) | automatic for `fig_list` screens (`fig_list_step` reports the first item) and the launcher; other scrolling content: `fig_nav_scroll_away(offset)` in `step`, offset = px its first item has moved up from rest (NaN: off screen). Over 72 px TimeText shrinks to 0.5, fades and rises 48 px, then hides; back within 72 px it fades in |
| Text | `fig_text(&TYPE_*, s, f, x, top, colour, a)`, `fig_text_c(…, cx, …)` centred; wrapped: `fig_layer(fig_text_layer(&FIG_TYPE_BODY_MEDIUM, s, wrap_w, max_lines, FIG_TEXT_CENTER), f, x, top, colour, a)` |
| Shapes, icons | `fig_rrect(f, x, y, w, h, FIG_RADIUS_*, c, a)`, `fig_circle(f, cx, cy, r, c, a)`, `fig_icon(f, FIG_ICON_*, cx, cy, FIG_ICON_SIZE_M, c, a)`, `fig_gfx_arc(FIG_X(f,cx), FIG_Y(f,cy), r*f->k, FIG_STROKE_* * f->k, a0, a1, c, a)` (radians, 0 at 3 o'clock, clockwise, round caps), `fig_divider(f, a, x, y, w)` |

Icons (`FIG_ICON_NONE` is 0: a zeroed struct has no icon): `FIG_ICON_CHECK CLOSE WIFI WIFI_OFF VOLUME VOLUME_OFF LIGHT_MODE MIC SETTINGS INFO BATTERY ADD REMOVE PLAY GROUPS
TIMER STOPWATCH PAUSE STOP LIST APPS POWER RESTART NOTIFICATIONS EXPAND_MORE BOLT EDIT LAPTOP HOURGLASS`, and
the weather set `SUNNY CLEAR_NIGHT PARTLY_CLOUDY_DAY PARTLY_CLOUDY_NIGHT CLOUD FOGGY RAINY RAINY_LIGHT SNOWY
THUNDERSTORM` and `GRID STRAIGHTEN TARGET TIMELAPSE COFFEE LOCATION REFRESH LOCK TROPHY CENTER_FOCUS`, and `SKIP_NEXT
SKIP_PREVIOUS VOLUME_UP VOLUME_DOWN KEYBOARD TERMINAL DEVICES OPEN_IN_NEW MUSIC_NOTE SCREENSHOT_MONITOR`, and
`LAPTOP_OFF`, and `CHEVRON_LEFT` and `UNDO BACKSPACE`, and
`WATCH`, and `LIGHTBULB`.
New ones are generated from Material Symbols by the maintainers' icon generator (an OS change: ask in an issue first).

A list item's draw callback gets its own coordinates `(0, 0)…(w, h)` through `f` (which carries the item's chord
scale) and `pressed`. Item i = 0 is usually the ListHeader (`h FIG_LIST_HEADER_H` (92), `w FIG_LIST_HEADER_W` (320), `r0 0`). A pressed state layer is the
content colour at 10 % over the container (`fig_rrect(…, on, a * FIG_STATE_PRESSED)`).

Gotchas the template shows:

- An AlertDialog closes itself after `.on_confirm` or `.on_dismiss` returns, unless the callback opened another alert
  or a ConfirmationDialog (`fig_confirm_show` replaces it). A tap on the content (`.on_content_tap`) leaves it open.
- `fig_alert_open` copies the struct and its `.title` and `.text` (up to 191 and 447 bytes): any buffer will do.
  `fig_notify` and `fig_confirm_show` copy theirs too.
- A list lays out its items at `fig_list_reset`: call it again when the number of rows or a row's height changes.
  At most `FIG_LIST_MAX` (48) items.
- Rebuild rows only when something they show changes (a version counter, the minute), not every frame.
- Draw and hit-test from the same numbers (one function or macro for a control's box), so they can't drift.
- `fig_text` doesn't wrap or cut: for text that varies, use `fig_text_layer` with a width and `max_lines`.
- The FPU is single precision: `float` and `sinf/sqrtf/ceilf`; `double` maths is software (fig_now() is a double:
  subtract first, then convert).

### The pill slider (`fig_pill.h`)

design/round-shell/slider.md describes the family in full. It is one shape family. A capsule, or the disc (a capsule with equal sides), is cut by a domed edge into two segments with a gap:
the fill and the rest. On the disc the fill is an EdgeButton grown: at 112 px tall it is the Small button. The value rides
the edge in the rest, ahead of the finger, and hops into the fill when the rest runs out; the icon stays at the fill's root.

**A slider's drag axis is perpendicular to the way its surface leaves.** A page pushed from content leaves sideways, so a
full-screen slider is vertical and a swipe right is still back: never put a disc or a half on a `FIG_SWIPE_CONTENT` screen
(an error at run time). A list row is horizontal, and keeps its drags with `.swipe_claim`.

| Size | Vertical | Horizontal | Use |
| --- | --- | --- | --- |
| `FIG_PILL_S` | 64 × 216 | 236 × 64 | inline; its target grows to 96 px |
| `FIG_PILL_M` | 104 × 268 | 414 × 104 | a list row |
| `FIG_PILL_L` | 150 × 300 | | beside content |
| `FIG_PILL_HALF_L`, `_HALF_R` | 214 wide, full height | | two sliders on a page |
| `FIG_PILL_DISC` | 454 × 454 | | a whole page |

```c
static float level = 0.6f;                 // 0…1, yours; change it and the pill follows
static fig_pill_t P;
static void fmt(float v, char *o, int n) { snprintf(o, n, "%d", (int)(v * 100 + 0.5f)); }
static void changed(float v, bool done, void *ctx) { apply(v); if (done) save(v); }   // each step; done: on release
static void enter(void)
{
    P = (fig_pill_t){ .axis = FIG_PILL_V, .size = FIG_PILL_DISC, .value = &level, .icon = FIG_ICON_VOLUME,
                      .icon_off = FIG_ICON_VOLUME_OFF, .format = fmt, .changed = changed };
    fig_pill_init(&P);
}
static void step(float dt) { fig_pill_step(&P, dt); }
static void still(const fig_xf_t *f, float a) { }                       // .draw must exist; nothing here changes
static void moving(const fig_xf_t *f, float a) { fig_pill_draw(f, a, &P); }
static bool box(int b[4]) { return fig_pill_moving_box(&P, b); }        // only the band around the edge is sent
static void press(float x, float y, bool d) { fig_pill_press(&P, x, y, d); }
static void tap(float x, float y) { fig_pill_tap(&P, x, y); }
static bool drag(int p, int axis, float dx, float dy, float v) { return fig_pill_drag(&P, p, axis, dx, dy, v); }
static const fig_screen_t PAGE = { .enter = enter, .step = step, .draw = still, .draw_moving = moving, .moving_box = box,
                                   .press = press, .tap = tap, .drag = drag };
```

- **Stops**: `.stops` (each 0…1) and `.n`. The fill stays on the finger while dragged, the value steps under it and clicks at each
  stop, and on release the fill springs to the stop. Stops under 24 px apart are an error at run time.
- **A tap** sets the value on S, M and L. On a disc or a half it moves one stop (or 1/16) toward the finger, and a tap in the
  first 300 ms does nothing: a slider that fills the screen must not jump on a stray touch. `.tap_sets` makes it set
  instead, when a stray touch costs nothing (Timer's length).
- **The ends** close: the edge moves continuously to 0, where the fill is gone, and to 1, where the rest is. `.no_fold` keeps both at their least.
- **Over an EdgeButton**: `.floor` (the y of the fill's root), `.tonal` (Start stays the brightest thing), `.center_value`,
  as Timer's setting page (`apps/timer`). `.nub` and `.nub_hi` set the least of the fill and of the rest, `.value_role` the type.
- **A row in a list**: the item draws nothing and keeps its `f`; `draw_moving` draws the pill through that `f`, so only its
  band is sent; press, tap and `fig_pill_swipe_claim` work in screen px. `sys/settings_app.c`, Display.
- **Two on a page**: `apps/controller`, the sound page (the union of the two boxes).
- **Two on a page** read apart in one family: `.tone = FIG_PILL_TONE_QUIET` (a light grey) and `_NEUTRAL` (the primary), both on a grey rest, so two sliders side by side don't clash in hue (sound and brightness: Controller's sound page, Sample UI's halves). `_INFO`, `_WARNING`, `_SUCCESS` take a semantic hue each, for when the colour means something (fill, rest and ink from that role; also on the rim slider and `fig_split`).
- **Colours**: the fill is `primary` with `onPrimary` (`.tonal`: `primaryContainer`, `onPrimaryContainer`); the rest is the role
  `pillRest` with `onPillRest`: the scheme's grey (a vivid scheme: a dark tone of the hue opposite the seed's).

The rim slider is the same split on a circle (`fig_rim_slider_t`: `.r`, `.width`, `.a0`, `.a1` in degrees clockwise from 12
o'clock, `.dot`, `.gap`, `.value`, `.changed`; `_init`, `_step`, `_draw`, `_press`, `_tap`, `_drag`, `_hit`, `_moving_box`). A drag round
it is relative, a tap sets. Give it `.swipe_claim` with `fig_rim_slider_hit`. `apps/controller`, the dial.

`fig_split(f, a, &(fig_split_t){ .edge = 276, .from = FIG_SPLIT_TOP, .draw_card = card })` is a card in the fill's shape over
black, running to 6 px from the glass: its shapes are clipped to it, text isn't, and text on art needs its own scrim. Below
it, inside the chord, nothing in the last 50 px but an EdgeButton or a rim slider. The top bar sits on the card, unchanged.

There is no ✕ on a slider, and no top row: back is the swipe. The golden tour of the whole family is
`tools/host/scenarios/p6-pills.scn`, on host-only fixture screens (`tools/host/src/fixture_pills.c`).

### The circular controls (`fig_circular.h`)

figOS has eight controls made for the round glass, which
design/round-shell/circular/circular.md describes. `fig_circular.h` and its code are the source of their geometry,
colours, springs and gestures. Each is used like the pill slider: set its fields, `_init` on enter, `_step` in step, `_draw` in
`.draw_moving` with `_moving_box` as the screen's `.moving_box` (only what moves is sent), and forward `_press`, `_tap`,
`_drag`; `_claim` is the screen's `.swipe_claim` where a horizontal drag is the control's. Angles are degrees, 0 at 12
o'clock, clockwise. A click a detent (at most one every 40 ms); the finger drives the value 1:1; release springs to the
detent; a flick projects with Android's fling. The value is yours (a pointer): change it and the control follows.

| Control | What it is | App |
| --- | --- | --- |
| `fig_carousel_t` (carousel) | a big circle on the glass's centre (`.cy` 233), its neighbours smaller and dimmed past the glass; drag sideways (`.swipe_claim` claims only its row; Timer pushes it as a page that rises), a tap on a side brings it in, on the middle `.picked`; the name above changes in place; the items are yours (`.draw_item`), so the carousel gives the motion and the app gives the look | Timer's presets, Sample UI |
| `fig_dot_dial_t` (dot dial) | just a dot on an invisible circle (r 160), grabbed anywhere on the band (r 104…200) and turned, relative to the grab; a hairline while held; `.disc_r` and `FIG_FIELD_DOT` for a black disc in an orange field | Timer's Custom |
| `fig_wheels_t` (twin wheels) | two wheels turning inside the glass, the box a lens (rows cut by its edge, big inside, small outside); the next value below the current one (values increase downward; a drag up brings larger ones in from below); vertical drags, one wheel a half; `.link` drives one from the other; `FIG_FIELD_LIGHT` for a light page | Timer's Alarm page |
| `fig_mode_dial_t` (mode dial) | buttons on a turning dial with no ticks, the one at 12 o'clock opened into a capsule with its name, the middle says what it does; turning only chooses (the screen's EdgeButton applies) | Sample UI |
| `fig_thermo_t` (thermostat) | the value with the last one ghosted behind it, a tick ruler on a big arc under one red indicator, a flat kidney-shaped knob; drag sideways, a tap on a half is one step; on `FIG_FIELD_HEAT` | Sample UI |
| `fig_ring_t` (completing ring) | a thick ring, the filled part one flat piece with round ends, full width at every value (at 0 its round end alone at 12); the centre a button that moves to the next parameter (`.params`, 1…4); on `FIG_FIELD_RING` | Sample UI |
| `fig_slices_t` (slice chart) | a chart whose slices are sliders along their radius; the fill is the slice's own shape (the same corner radius at every value); `.total` keeps a sum | Sample UI |
| `fig_pad_t` (cross pad) | two clean lines and one dot on a field: a picker (`.magnet`), one that springs back, or driven by the app (`fig_pad_drive`); on `FIG_FIELD_PAD` | Level |

```c
static float target = 21, was = 19.5f;
static fig_thermo_t K;
static void changed(float v, void *ctx) { send(v); }                 // on release (or a tap); *previous is updated
static void enter(void) { K = (fig_thermo_t){ .value = &target, .previous = &was, .field = FIG_FIELD_HEAT, .changed = changed }; fig_thermo_init(&K); }
static void step(float dt) { fig_thermo_step(&K, dt); }
static void still(const fig_xf_t *f, float a) { }
static void moving(const fig_xf_t *f, float a) { fig_thermo_draw(f, a, &K); }
static bool box(int b[4]) { return fig_thermo_moving_box(&K, b); }
static void press(float x, float y, bool d) { fig_thermo_press(&K, x, y, d); }
static void tap(float x, float y) { fig_thermo_tap(&K, x, y); }
static bool drag(int p, int ax, float dx, float dy, float v) { return fig_thermo_drag(&K, p, ax, dx, dy, v); }
static bool claim(float x, float y) { return fig_thermo_claim(&K, x, y); }
static const fig_screen_t MAIN = { …, .draw = still, .draw_moving = moving, .moving_box = box, .press = press, .tap = tap,
                                   .drag = drag, .swipe_claim = claim, .field = FIG_FIELD_HEAT };
```

- Text that the controls set: `fig_circ_text(st, s, f, x, y, k, colour, a)` centres a line on (x, y)
  (the baseline at y + 0.35 em) and scales it smoothly by k (a carousel item's number as it grows).
  `FIG_TYPE_NUMERAL_DISPLAY` is their numeral: 96 px, proportional figures at the normal width (scale it).
- Each app above has its tour; the golden tour of the controls themselves is `tools/host/scenarios/p8-circular.scn`, on
  host-only fixture screens (`tools/host/src/fixture_circular.c`).

### Sensors

Apps see every sensor in the **screen's** frame, never the chip's: the IMU (`fig_imu.h`) reports x toward 3 o'clock,
y toward 12, z out of the glass, in g, on every board. A tilt toward 12 o'clock is +y; a Level bubble moves toward the
raised edge. The OS maps the chip to the screen per board: the default in `core/imu.c`, recorded in the board's device
profile (`tools/figos/profiles/*.json`, `"imu"`), checked against each other by `make test` (`tools/check-sensors.py`).
Don't remap axes in an app. Setting `imu.axes` (e.g. `-y+x+z`) overrides the mapping for a board being brought up.

Each sensor has an entry in the profile (`"imu"`, `"rtc"`, `"pmu"`, `"mic"`, `"speaker"`, `"touch"`): what the OS
reads from it, its constants, and `"verified"` (what was checked on the board and how, or "not verified" and what would
verify it). `tools/check-sensors.py` checks every value that has a constant in the firmware (addresses, the IMU axes,
the tz default and SNTP servers, the low-battery level, the audio format, gain and default volume, the touch
mirroring; the codec and touch addresses and the PA pin once `managed_components/` exists). Change one side, change
the other.

New board bring-up (the console's commands go through `bin/figos dev --target board console CMD`, their output in
`… log N`; record each result in the profile's `"verified"` with the date, and run `make test`):

- **IMU**: open Level, lay the board flat (bubble centred), lift 12 o'clock (the bubble must go to 12), lift 3 o'clock
  (it must go to 3). If not, find the mapping with `imu` (the screen-axis reading; standing on its 6 o'clock edge the
  board must read y +1 g), set it in imu.c and the profile. The simulator's `tilt` and `accel` act in screen axes, so
  they can't catch a wrong mapping: only the board can.
- **Touch**: `trace on`, then a finger near 12 o'clock and near 3 o'clock: the `@T` lines in the log must read y near
  0, then x near 465 (else fix `touch_flags` in board.c: swap/mirror). `in tap`/`drag` bypass the chip: they don't verify it.
- **PMU / battery**: the boot log has no "no AXP2101"; Settings › Battery with a battery fitted, cable in and out: the
  percent, On USB power / On battery, Charging / Not charging. No battery or no PMU reads -1 (shown as 0 %).
- **RTC**: figOS doesn't use one. The time is SNTP's after Wi-Fi, the computer's on USB, or set by hand (Settings ›
  Date & time); until then TimeText and the faces say "Time not set" (sys/clock.c, design/os/time-setting.md; console
  `time`, `time unset`). A board that has one: probe it in board.c first and record it.
- **Mic**: `mic 3`, speak: the peak must be well above a silent `mic 3`; then a Notes Quick note must transcribe.
  `mic inject` replaces the mics (it doesn't verify them).
- **Speaker**: `tone` (also played at every boot) must be heard at volume 7 and 10 and not at 0 (quick settings).

### Colour, type, spacing and motion tokens

- **Colour**: `const fig_theme_t *th = fig_theme();` inside draw. The roles in `fig_theme_t` (`fig_theme.h`), all of
  them:
  - the scheme: `primary primaryDim onPrimary primaryContainer onPrimaryContainer tertiary onTertiary secondaryDim
    surfaceContainerLow surfaceContainer surfaceContainerHigh onSurface onSurfaceVariant outline outlineVariant
    onBackground error onError errorContainer onErrorContainer errorDim`;
  - for particular parts: `timeText` (TimeText, onBackground at tone 80), `track` (the scroll indicator's track),
    `pillRest onPillRest` (the pill slider's rest, below), and `seed` (the seed colour itself, an avatar's fill, and
    no role);
  - the semantic colours `success … onInfoContainer` and the seed tones `toneField … vivid`, both below.

  Background is black (draw nothing). figOS ships schemes for the seeds 0xD97757 0xF3AE07 0x9BC2E5 0xFACD35 0xE52B3F
  0xFA674F (plus 0x8858F8, the system's, and two greys); any other seed gets the nearest by hue, so pick one of these.
  Wear's dark schemes are muted on purpose, so that only your own art (a character, a chart) carries strong colour. A
  warm seed's (red, orange, yellow) surfaces, outlines, text and primaryContainer are plain grey, because at those
  dark tones its hue read brown.
- **Vivid schemes**: `.seed = 0xFA674F | FIG_SEED_VIVID` gives the app the seed's Material TonalSpot scheme, with more
  of its hue in the containers, in place of the neutral one. No app in `apps/` uses it, because its containers
  read brown. The OS's chrome over the app (EdgeButton, top bar, blind, dialogs) takes it too.
- **Seed tones** (every scheme): `toneField toneBand toneKnob toneKnobHi toneGhost toneTick vivid`, flat tones of the
  seed's hue for shapes on black that aren't containers (the mode dial's items are `toneKnobHi`; `vivid` is the seed at
  full strength: a mark, an indicator).
- **Colour fields** (`fig_theme.h`): a screen built on one flat colour asks for it:
  `.field = FIG_FIELD_HEAT` (the thermostat's yellow), `_DOT` (the dot dial's orange round a black disc), `_RING` (the
  completing ring's warm grey), `_PAD` (the cross pad's cream), `_LIGHT` (the twin wheels' light page). The OS fills the glass with it under the screen's `.draw` (through its transform) and
  draws its top bar's capsule in the field's `bar` and `barInk`. Its tones, inside draw: `const fig_field_t *F =
  fig_field(FIG_FIELD_PAD);` (`field band lower knob knobHi ghost tick vivid disc boxFill`, the roles as they read on
  it, `bar barInk status`); `fig_field(FIG_FIELD_NONE)` is the theme and its seed's tones. figOS defines these values
  in `circ.c`, and sends them so the panel's RGB565 dither lands on them. Rule 1 still holds: colours come only from
  `fig_theme()` and `fig_field()`. A light field costs AMOLED power black doesn't: keep it to screens whose look depends
  on it.
- **Semantic colours** (the same in every scheme): `success onSuccess successContainer onSuccessContainer`
  (a Material green: level, done, connected), `warning onWarning warningContainer onWarningContainer` (low, soon),
  `info onInfo infoContainer onInfoContainer` (a neutral notice). Use them outside your seed's
  scheme when the colour means something (Controller's "connected", a goal met); not as decoration. Material tones
  on dark: the colour at tone 80, content on it at 20, its container at 30, content on the container at 90.
- **Type**: `FIG_TYPE_DISPLAY_* FIG_TYPE_TITLE_* FIG_TYPE_LABEL_* FIG_TYPE_BODY_* FIG_TYPE_NUMERAL_*` (`fig_text.h`;
  `FIG_TYPE_NUMERAL_DISPLAY`: the circular controls' proportional numeral, 96 px). Buttons use
  LABEL_MEDIUM / LABEL_SMALL; big numbers NUMERAL_LARGE.
- **Spacing**: `FIG_SPACE_XXS…XXL` (4, 8, 12, 16, 24, 32, 48 px: Material's 4 dp scale) and container padding
  `FIG_PAD_CHIP` (8), `FIG_PAD_BUTTON` (16), `FIG_PAD_SCREEN` (24) in `fig_theme.h`; no spacing literals. Text in a
  container: `fig_text_fit(roles, n, s, w, h, pad_x, pad_y)` picks the largest role that keeps the padding clear (width
  by advance, height by cap height), and `fig_text_mid(st, s, f, cx, cy, colour, a)` centres it optically by its cap
  height. 2048's tiles are the example.
- **Shape and size** (`fig_theme.h`; the values are the ones the toolkit draws with, on Wear's scale in
  design/round-shell/wear-m3-spec.md §7.5):
  - corner radius: `FIG_RADIUS_S` (16), `FIG_RADIUS_M` (36: a card), `FIG_RADIUS_L` (52: a button row, a list item's
    `r0`), `FIG_RADIUS_FULL(h)` (half the height: a stadium or a circle);
  - stroke width, multiplied by `f->k` when drawn through `f`: `FIG_STROKE_HAIRLINE` (2: a divider),
    `FIG_STROKE_MARK` (4: ticks, a small ring round an icon), `FIG_STROKE_TRACK` (8: a thin ring at the rim),
    `FIG_STROKE_INDICATOR` (12: the scroll and level indicators), `FIG_STROKE_RING` (16: a progress ring),
    `FIG_STROKE_RING_L` (24: a large progress ring); `fig_divider(f, a, x, y, w)` draws a hairline in outlineVariant
    at 60 %;
  - icon size: `FIG_ICON_SIZE_S` (24), `FIG_ICON_SIZE_M` (36), `FIG_ICON_SIZE_L` (48), `FIG_ICON_SIZE_XL` (64);
  - state layers: `FIG_STATE_PRESSED` (0.10: the content colour over the container while a finger is down),
    `FIG_STATE_DISABLED` (0.38: content that can't be used now);
  - `FIG_TARGET_MIN` (96): the smallest touch target, across and down;
  - lists (`fig_list.h`): `FIG_ROW_W` (414), `FIG_LIST_HEADER_W` (320), `FIG_LIST_HEADER_H` (92), and
    `fig_list_reset(L, FIG_LIST_PAD_TOP, FIG_LIST_PAD_BOTTOM, atEnd)` (62 and 48);
  - colour helpers (`fig_gfx.h`): `fig_color_mix(a, b, t)` blends two roles (a at 0, b at 1);
    `fig_color_dim(c, k)` takes a role toward black and keeps it opaque;
  - `FIG_PI` (`fig_gfx.h`) for angles, `FIG_REF_C` (233) for the middle of the glass.

  The lint warns on a number in these places (What figos check refuses, above). A number that places something on the
  glass (a hero's y, a ring's radius) stays a number.
- **Motion**: `fig_spring_t` with `fig_spring_init(&s, value, SPEC, threshold)`, `fig_spring_to`, `fig_spring_step(&s, dt)` in step;
  read `s.value` in draw. SPEC: `FIG_SPRING_WEAR_EXPRESSIVE_{FAST,DEFAULT,SLOW}_SPATIAL` (position, size: they overshoot a
  little), `FIG_SPRING_WEAR_STANDARD_*_SPATIAL` (no overshoot), `FIG_SPRING_WEAR_{FAST,DEFAULT,SLOW}_EFFECTS` (fades, colour).
  Screen transitions are the OS's.
- **Sound**: `fig_sfx(FIG_SFX_CLICK)` on every tap that does something; `FIG_SFX_SUCCESS/FAILURE/START/NOTIFY`;
  `FIG_SFX_ALARM` (a rising chime) and `fig_sfx_gain(kind, 0.25…2.5)` for a sound that escalates: there is no vibration
  motor, so an alarm repeats louder until the user acts (`apps/pomodoro`).
- **Settings** (`fig_settings.h`): `fig_settings_get(&APP, key, buf, n)` / `fig_settings_set(&APP, key, value)`: strings, your
  app's own (no other app sees them, and the system's, the Wi-Fi password among them, can't be reached), keys ≤ 15 bytes.
  In a scenario: `set APP/KEY VALUE`.

### Geometry

466 × 466 px, round; the middle is (233, 233) (`FIG_REF_C`); 2 px a dp. Wear's margins: list items 414 wide
(`FIG_ROW_W`), centred; content starts below TimeText (y ≥ 62, `FIG_LIST_PAD_TOP`); keep text inside the circle (lists
do it for you; elsewhere centre it). Touch targets ≥ 96 px (48 dp, `FIG_TARGET_MIN`). These are the 466 reference space on every board: built for a 240 px panel (`--profile
crowpanel-1.28`, tools/host `make SIZE=240`) the same coordinates, touches and moving boxes are drawn scaled by
240 / 466 (design/os/multi-size.md, phase 1). Write `FIG_REF_W`/`FIG_REF_H` (466) for the width of your coordinates;
`FIG_W`/`FIG_H` are the panel's pixels.

## Rules

`figos check` enforces the rules marked ✓.

1. ✓ Colours only from `fig_theme()`; no `fig_hex(0x…)`/`fig_rgb(…)` literals in apps.
2. ✓ Text only in TYPE_* roles; never `gfx_text*`.
3. ✓ Never block: no `vTaskDelay`, tasks, semaphores, sleeps. Apps run on the frame loop; keep state and look at
   `fig_now()` in `step`/`on_frame`. A frame callback that blocks 3 s or never returns stops the simulator's run with
   the app and the screen named (the task watchdog; on the board, a reset).
4. ✓ (colour) Every shot and film frame is checked for greys that carry a tint (a flat area shown with chroma 6–22
   levels, such as a warm seed's grey turned brown) and for the dither's cast (R or B moved against G by 4 levels or
   more), with the dither averaged out; goldens fail when a flat area's colour moves by more than 2.5 levels, though
   each pixel is inside ±8. `figos sim --glass` shows the glass view, a panel transform that stays uncalibrated until
   it is measured (tools/host/README.md).
5. ✓ (layout) Every screen at rest is checked for: text cut by the glass, touch targets under 48 dp (96 px), text or
   targets under the top bar or TimeText, overlapping text, a list whose last row doesn't end at full size and
   tappable, and drawing outside the box the OS gave you (a list row, your hero, your tile's main slot). Each fails
   `figos check` and `figos sim` with `layout-CHECK-N.png`, the screen with the problem boxed in red. A design call
   goes in `apps/NAME/allow.txt` with its reason (`text-overlap | 2048 | *  # "Game over" over the board on purpose`).
6. ✓ Screens and dialogs change only on the frame loop. A console command (`fig_console_add`) runs on the console's
   task: it sets a flag, and `on_frame` acts on it (`fig_nav_push`, `fig_alert_open` …). Called from another task, the
   simulator stops the run (`host: fig_nav_push() called from task "console"`); the board logs an error and does it a
   frame late.
7. ✓ Never touch the frame buffer (`gfx_rgb`), `gfx_begin/end`, the panel or the board's display calls.
8. ✓ (budget) No translucent full-screen fills held across frames; the simulator fails a run where the app paints
   over half the panel translucent for 15 frames in a row.
9. ✓ (budget) Smooth on the board by the cost model (calibrated: design/os/performance.md, "The cost model"): at most
   10 % of the app's frames on the glass over two refreshes (33.65 ms: under 29.7 fps), no motion of the app's (5
   frames or more drawn in a row) whose typical frame comes under 25 fps, however short, and no frame of the app's over
   100 ms. A frame is the app's when one of its screens is on top and the OS isn't moving anything. Screen transitions
   (push, back, opening from the launcher), dialogs, the top bar's blind, notification cards and the system's screens
   are the OS's: `figos check` prints them as one more line, `OS motion`, and doesn't count them against the app, and
   figOS's own `make test` compares them with `tools/host/os-motion.txt` (a warning, since the Mac's load moves them;
   `FIGOS_HOST_TIMING=strict` fails on it). figOS's `make test` also prints the apps' `smooth` and `no stalls` as
   warnings, and `FIGOS_HOST_TIMING=strict` fails on them. The app's screen still costs what it costs to
   draw, in its own frames and inside the OS's. The films, GIF and MP4 of `figos sim APP SCENARIO` come from a run
   paced as the board is (each frame on its refresh edge), so they show the board's cadence (59.4, 29.7 or 19.8 fps)
   and the stutter of a late frame.
   These budgets depend on the computer, on every operating system: the cost model scales your computer's drawing time
   by one factor (`draw_scale`), fitted on the maintainers' 14-inch MacBook Pro, so a slower or busy computer can fail a
   correct app. `FIGOS_HOST_TIMING=warn` prints `smooth` and `no stalls` as warnings instead of failures. The board is
   the real judge. docs/known-issues.md, "Performance", lists what is slow today (the OS's transitions, toolkit lists
   at about 15–20 fps).
10. ✓ (budget "idle") A screen standing still sends nothing: from 2 s after the last touch, button, tilt, transition,
    dialog or notification, a screen may send at most 360,000 px a second. That is about two whole frames a second,
    enough for a time shown in seconds, which goes out in two frames, one per buffer. Change what you draw only when
    what it shows changes: whole seconds, whole pixels (the template's ring); something that moves on its own goes in
    `.draw_moving` with its box. A screen that sends a frame every frame at rest fails. `FIGOS_HOST_IDLE_LOG=1` prints
    each frame sent at rest. What a check finds that is a design call goes in the app's `allow.txt`
    (`check | screen | label  # why`), with the reason. A budget line (`smooth`, `no stalls`, `idle`) names one screen
    exactly, as its `.name`: `idle | stopwatch | *  # the hundredths run every frame`. It excuses that screen's frames
    and no others, and `figos check` prints how many frames each line excused. `figos check` fails an allow.txt whose
    budget line has `*` for the screen: such a line would also excuse every screen added later, and the budget would
    protect nothing. Fix a slow screen before you allow it, and give the board's numbers in the reason. Without a
    board, give the cost model's numbers from `figos check` (the fps, how many frames were slow) and write "cost model
    only" after them, so a reader knows no board confirmed them.
11. ✓ Static RAM ≤ 8 KB (`.data`/`.bss` are internal RAM on the board, which Wi-Fi needs); buffers in PSRAM, said
    explicitly: `heap_caps_malloc(n, MALLOC_CAP_SPIRAM)` (plain malloc over 32 bytes also lands in PSRAM with this
    sdkconfig; the simulator counts it there); internal heap growth ≤ 16 KB. The simulator's memory is what the board
    had free at the end of boot with the apps registered and Wi-Fi up: about 30 KB of internal RAM and 4,270 KB of PSRAM free when your app starts.
    An allocation past it returns NULL (handle it) and fails `figos check` ("no failed allocations"); `alloc fail
    internal|psram N` in a scenario tests your app's handling.
12. ✓ No ESP_LOGE in a normal run; nothing drawn outside what the frame sends (`--check`).
13. Motion from the FIG_SPRING_WEAR_* specs (lint warns on literal specs); raw `gfx_fill_*` ignores the transform (lint
    warns); double libm calls (lint warns).
14. Every screen in `scenarios/tour.scn`; look at the contact sheet before saying it's done.
15. Don't change `components/figos` (the OS) or another app to make yours work without saying so; OS changes need
    `cd tools/host && make test` to pass, and goldens updated only for intended changes (`make update-goldens`). The
    OS's motion is compared with `tools/host/os-motion.txt`: judge a change to it with `FIGOS_HOST_TIMING=strict make
    test` on an idle Mac, and after an intended change `make os-baseline` writes it again; look at the numbers before
    you commit them.
    figOS's own `make test` runs a fixture main (`tools/host/src/os_test_main.c`: a fixture stopwatch and Timer only), so adding
    an app to `main/main.c` doesn't move the OS's goldens; each app's goldens are its own (`figos check`).
16. ✓ The top bar (`fig_top_bar.h`, design/round-shell/top-bar-pattern.md): one blind button (the capsule, no chevron),
    TimeText only in time-related apps, a status only as plain text (no icon); nothing in the top bar pushes a page (Settings: `.settings_menu`, a submenu);
    every blind keeps its handle; a blind has two rows or more; buttons within ±56° of 12 o'clock and TimeText within
    ±62°; icon-only slots and statuses carry `.a11y` (all logged as errors when the bar is built; the lint catches the
    constant cases).

## Scenarios and device commands

One command a line, `#` comments. The same words go to `bin/figos dev` (a running simulator) and, where the board
supports them, `bin/figos dev --target board`.

| Command | |
| --- | --- |
| `open ID`, `home` | jump into an app's first screen (from the face) / back to the face |
| `notify ID TITLE\|TEXT`, `tour` | a notification from that app (board: spaces as `_`) / the gesture tour from the face |
| `tap X Y [S]`, `hold X Y [S]` | a finger for S seconds (0.1 / 1.0) |
| `drag X0 Y0 X1 Y1 S`, `down X Y`, `move X Y`, `up` | a finger moving |
| `swipe up\|down\|left\|right\|back` | across the middle (back: from the left edge) |
| `press top\|bottom`, `button top\|bottom press\|hold\|double\|down\|up` | a click (top: as the table above; bottom: the launcher) / press 80 ms, hold 800 ms, two presses 120 ms apart (lock), or by hand; `console lock`: the screen off at once |
| `wait S`, `frames N` | let it run |
| `shot NAME` | NAME.png (466 × 466, as the panel shows it) |
| `film NAME N [EVERY]` | the next N frames on one strip, each labelled with the estimated ms on the board |
| `record DIR`, `record stop` | every frame as PNGs; `figos sim APP SCENARIO` records automatically for the GIF/MP4 (60 s at most): `record stop` before a long wait |
| `battery N [charging]`, `tilt G`, `accel X Y Z`, `shake`, `seed N` | the board's inputs |
| `knob +N\|-N [S]`, `knob press\|hold [S]\|down\|up` (host) | a board with a knob (the CrowPanel): N detents over S s / its press (the top button); the window: wheel or `[` `]` turn it, `\` or Enter press it |
| `leds`, `leds on\|off`, `expect leds lit N\|dark` (host) | a board with LEDs: what they were sent (`ok leds RRGGBB …`, as the board's console) / shots also as `NAME.leds.png` (the LEDs glowing round the glass at their places; the contact sheet and films too; on by default, `--no-leds` from the start) / how many are lit now; the window shows them always |
| `alloc fail internal\|psram\|any N` (host) | the next N allocations from that pool return NULL, as when the board's memory runs out |
| `face md\|bd\|co\|cd\|picker\|edit\|leave\|reload\|app ID\|off` | a face at once, the picker, the editor; an app as the face, or a face again (board too) |
| `set KEY VALUE`, `set APP/KEY VALUE`, `console CMD ARGS` (host) | a system setting, or an app's (`-`: empty); an app's console command (`console timer 600 272 run`, `console stopwatch 95 run`) |
| `info`, `log N`, `budgets` (dev only) | the screen on top, the last log lines, the budgets so far |
| `expect screen NAME`, `expect app ID`, `expect text WORDS`, `expect no-text WORDS`, `expect target WORDS`, `expect dialog`, `expect no-dialog`, `expect still`, `expect setting KEY VALUE` | what must be true now: the screen on top (its `.name`), the app in front, text on the screen (any the toolkit drew, TimeText and the top bar's labels too), a dialog, no transition, a system setting's value. A failed one fails the run (`FAIL tour.scn:155: expect screen notes settings: the screen is "notes"`) with `expect-fail-L155.png`, the screen then; in `figos dev` it replies `err …`. Put one after each tap that should open something: a missed tap then fails instead of shooting other screens |
| `frame-ms N` | the frame loop waits N ms between frames instead of 33 (a loop as slow as the board's; 0: back to 33) |
| `http reply MATCH STATUS FILE\|-`, `http fail MATCH`, `http offline on\|off`, `http hold`, `http release`, `http clear` (host) | the HTTPS client's answers: a request whose URL contains MATCH gets STATUS and FILE (relative to the scenario) 0.3 s later; status 0; Wi-Fi down; answers wait / come; no rules (the run's report lists the requests) |
| `link host NAME\|COMPUTER\|app:caps[;app] [granted]`, `link up\|down\|drop NAME`, `link reply PATH STATUS TEXT\|-`, `link msg NAME\|APP\|PATH\|TEXT`, `link hold\|release`, `link pair NAME\|COMPUTER\|apps`, `link pair-confirm\|pair-decline\|pair-mismatch`, `link down NAME asleep\|app\|other\|silent\|away`, `link wifi off\|on` (host) | figOS Link's network as the scenario plays it: a paired host app (granted: its apps switched on; `link host NAME\|COMPUTER\|apps\|APP`: the Mac app it runs in), it answering or not and why (asleep, its app not running, another network, stopped answering, turned away), a request's answer (STATUS 0 or DENIED, OFFLINE, REMOTE…), a message from it, answers held, a host app at the open pairing window (code 123 456) and what the computer does |
| `text tap\|hold WORD\|WORD#N\|AT [S]`, `text handle\|grab caret\|start\|end DX DY [S]`, `text where WORD` (host) | the text view on screen (`fig_textview.h`): a finger on a word (its middle) or a byte's caret; a handle dragged by DX DY (grab: left down until `up`); the point printed |
| `finger on\|off` (host) | a fingertip, not a mouse point: a contact that can't report within 16 px of the rim, a little jitter, a drag that lifts still moving (release velocity), `swipe back` from 22 px in |
| `trace on\|off` | every touch sample as `@T t event on x y owner=… top=… k=… p=…` (the gesture recogniser's view; board too) |

On the board, `bin/figos dev --target board COMMAND` sends the same words to the firmware's console (`in tap 233 200`,
`in button bottom double`, `info`, `open timer`, `home`; `shot` and `log` from the serial reader): the board must be
plugged in with the serial reader running (`bin/figos-board serial`).

Headless runs use a fake clock (deterministic, faster than real time: `wait 300` takes a few seconds). The window and
`--headless` simulator run in real time on the Mac's clock.

## Give your app a computer side (figOS Link)

First ask whether the app needs one. Data from the internet: the HTTPS client (`fig_http_get`) to a public or your own
web API (Weather). Telling a server something: a POST to it (`fig_http_request`). Home automation: Home Assistant's
HTTP API (figOS has no MQTT client). A host is for
what only a computer can do: drive its apps (Apple Notes, keystrokes, a coding agent), read its files, or push to the
device without a public server. Then the app has two halves, and you write both:

**The device side** (`fig_link.h`; the reference app is `apps/controller`). The OS owns pairing, keys and grants:
the user pairs a host app once (Settings › Connected devices › Pair, a 6-digit code on both screens) and switches on,
per figOS app, what it may reach. Your app only talks to host apps granted to it.

```c
#include "fig_link.h"
static void on_link(const fig_link_event_t *e, void *ctx)
{
    if (e->kind == FIG_LINK_EV_MESSAGE && !strcmp(e->msg->path, "deck")) { /* e->msg->body, len: copy what you keep */ }
    if (e->kind == FIG_LINK_EV_REQUEST) fig_link_reply(&NAME_APP, e->request, FIG_OK, "{}", 2);   // now, or before e->msg->deadline
    // FIG_LINK_EV_REACH (a granted host app came or went), FIG_LINK_EV_GRANTS (the user changed what it may reach)
}
static void on_start(void)            // register in on_start: your screen in front then holds a session to its hosts
{
    fig_link_register(&NAME_APP, &(fig_link_app_t){ .on_event = on_link, .version = 1 });
}
static void got(int status, const fig_link_msg_t *reply, void *ctx) { /* status 0 or FIG_ERR_*; reply->body */ }
int id = fig_link_request(&NAME_APP, "act", body, len, &(fig_link_req_t){ .timeout_ms = 1000 }, got, NULL);   // 1…60,000 ms; .host 0: the only one
fig_link_send(&NAME_APP, "note/add", body, len, NULL, &msg_id);     // a live message (FIG_ERR_OFFLINE without a session)
```

- **Every state is a screen**: `fig_link_permission(&APP, 0)` is `FIG_LINK_ASK` (no host app serves this app: say what
  to install and offer Pair, `fig_link_request_permission`), `FIG_LINK_DENIED` (paired, not allowed: offer Allow, the
  same call), else `fig_link_reachable` / `fig_link_connecting` (connected, connecting; a "Retry" calls
  `fig_link_retry`). `fig_link_hosts` lists the host apps that serve it (several Macs: let the user pick, by `id`).
- **Say what's wrong with the OS's words**: `fig_link_status(&APP, host, &st)` gives one state per cause,
  with its title, body and one fix: `FIG_LINK_ST_CONNECTED`, `_CONNECTING`, `_NO_HOST` (Pair), `_DENIED` (Allow),
  `_APP_NOT_RUNNING` ("Notes Host isn't running on MacBook Pro" · "Open it, and turn on Start at Login in its menu":
  the Mac answered, its host app didn't), `_ASLEEP` ("MacBook Pro may be asleep": the router answers, the Mac doesn't; the
  OS tries to wake it once on its own, then `st.action` is "Wake"), `_OTHER_WIFI`, `_NOT_ANSWERING` ("stopped
  answering": Retry), `_NO_WIFI` (this device's), `_REFUSED` (the host forgot this device). Never write "Mac not
  connected" yourself. Draw it with `fig_link_status.h`: `fig_link_status_draw(f, a, &st, 120)` as a whole screen, with
  `.draw_moving` calling `fig_link_status_moving(f, a, &st, 120)` and `.moving_box` returning
  `fig_link_status_box(&st, 120, b)` (while it connects, the loading indicator in its disc), and its action as the
  screen's EdgeButton (`.edge_action` returning `st.action`, `.edge_tap` calling
  `fig_link_status_act(&APP, &st, answer, ctx)`); or `fig_link_status_card` as a list row whose tap is the same act
  (`fig_link_status_card_h` for its height; `fig_link_status_problem` says whether to show one). Read it a few times a
  second, not every frame. `apps/controller` (a screen) and `apps/notes` (a card above the list) are the examples;
  scenarios play each cause with `link down NAME asleep|app|other|silent|away` and `link wifi off|on`.
- **`FIG_ERR_TIMEOUT` means outcome unknown**: the host may have acted. Say so ("Didn't hear back from your Mac") and
  never retry an action on your own. `NOW` messages and requests are never queued: no session, no send.
- **Durable messages (SPEC §5.8)**, for what must arrive even if the Mac is asleep now (a note):
  `fig_link_send(&APP, "note/add", body, len, &(fig_link_send_t){ .flags =
  FIG_LINK_QUEUE, .ttl_s = FIG_LINK_NO_EXPIRY }, &msg_id)` (or `FIG_LINK_LATEST` with a TTL: only the newest per path),
  `fig_link_send_file(&APP, "note/voice", meta, mlen, data, len, &opt, &msg_id)` (≤ 512 KB). `FIG_OK` means it's in the outbox in memory; `EV_SAVED` says
  it's on flash and survives a restart (Notes shows "Saving" until then); it goes to the host app whenever that's there,
  in order, at least once (the host drops resends by number; use `msg_id` as your idempotency key on the host). `EV_SENT`
  (status 0: the host has it; else its refusal, or `FIG_ERR_DENIED`: the grant went) and `EV_EXPIRED` say what became of
  each; `fig_link_pending`, `fig_link_outbox`, `fig_link_unsend`. Set `.outbox_bytes` in `fig_link_register` (default
  64 KB, at most 1 MB). Actions must never be durable without a TTL; a note can be (late is fine, and no risk).
- **Taking a durable message from a host**: `fig_link_app_t.on_durable`, `fig_err_t on_durable(const fig_link_msg_t *m,
  void *ctx)`. Return `FIG_OK` only once what you need is safely kept: the host is told, and it never comes again. Return
  `FIG_ERR_BUSY`, `_FULL`, `_IO` or `_NO_MEM` when you can't take it now: nothing is recorded and the host sends it again
  later. Any other error refuses it for good. No `on_durable`: durable messages are refused. Don't act on it past
  `m->deadline`; `m->msg_id` is the same on a resend (a crash after your write brings it again). Scenarios: `link ack off|on`, `link queue NAME|APP|PATH|TEXT`.
- Messages and requests carry `msg_id`, the sender's id for them, the same on a resend: use it to make side effects
  idempotent. For a request it's the sender's operation id: `fig_link_req_t.op_id` gives one of your own when you repeat
  something safe to repeat. A request's `msg->deadline` (`fig_now()` seconds) is when the sender gave it up, counted from its
  arrival; `fig_link_request_live` says it's still worth finishing; past it `fig_link_reply` returns `FIG_ERR_EXPIRED`.
- Paths: 1–47 bytes of `a-z 0-9 . _ - /`; bodies ≤ 4,000 bytes (JSON is usual: `fig_link_json(msg)`). `fig_link_host_t.app_version`
  is the host's message version for your app: the two may differ, and what to do about it is yours.
- Grants change under you (a switch in Settings, a forget): requests in flight end with a timeout, and
  `FIG_LINK_EV_GRANTS` arrives; read the state again.
- Scenarios play the computer (`link host NAME|COMPUTER|app:caps granted`, `link up NAME`, `link reply PATH STATUS
  TEXT`, `link msg NAME|APP|PATH|TEXT`, `link hold`/`release`, `link pair …`, `link drop NAME`; below), so
  `figos check` tests every state without a network: `apps/controller/scenarios/tour.scn`.

**The host side**: your own program, on the computer, usually with the reference library `@figos/link`
(`link/js`, Node; `link/README.md` has a host in a page; `link/examples/hello` is 40 lines, `link/examples/controller`
the full reference). What you must do, which the library mostly enforces:
- Show the pairing code where the user sees it and resolve `onCode` true only after they said it matches the device.
- Keep the key where the library puts it (the Keychain); if the secret store fails, stop and say so.
- Expose "forget this device" (`host.forgetDevice(id)`): that is what a user does with a lost device.
- Use `msgId` to make side effects idempotent, and never start an action once `r.leftMs()` is 0 or less. Durable messages from the
  device (`m.durable`) come to `onMessage` once each (the library records what it handled before it acknowledges);
  throw `LinkError(Errors.BUSY)` to have one sent again later; `host.queue(device, app, path, body, { ttlMs })` keeps
  one for the device. The Python library (`link/py`, `figlink`) has the same API in snake_case. A host has limits: 64 requests waiting a
  session (`BUSY`), 60,000 ms a request, and `outboxBytes` / `outboxMessages` for `host.queue` (`FULL`).
- Decide yourself when the device may act (the Controller host: off until enabled per device, refused while the Mac is
  locked, dangerous actions only with the device's confirm).
- Upgrading the host keeps its `appId`, so its key and its paired devices stay.
- On macOS, permissions (Accessibility, Automation) are asked in the name of the app the host runs in: ship a host that
  needs them as a signed app (`link/README.md`, "Packaging a host on macOS").
- **Ship it as a Mac app, not a Terminal window** (link/README.md, "A Mac app in one command"): put an `app.json` (name,
  id = the host's `appId`, entry, the System Settings pane it needs) next to the host and run
  `node link/js/mac/make-app.ts FOLDER`: a menu-bar app with each device's state, Pair, Forget, Start at Login (off until
  the user turns it on), the pane it needs, its log, Quit; permissions asked in its own name; no App Nap; the host
  restarted if it dies. A per-device switch in its menu: `host.appSwitch({ label, get, set })`. The library keeps the
  host's port across restarts and fills in HELLO's `where`, which is what lets the device say "Open Notes Host on your
  Mac" instead of "not connected".
- **When the host lacks a permission, the device explains and the host opens the switch.** The host answers with
  what's missing and in whose name (`responsibleApp()`: "Terminal"); the figOS app shows it ("Switch on Terminal in
  Privacy & Security › Accessibility") with a button, "Open on Mac", that sends a request the host answers with
  `openMacSettings("accessibility" | "automation" | "localNetwork")`: System Settings at that pane, which needs no
  permission itself. When the user has switched it on, the host says so (the Controller sends its deck again).
  `apps/controller` and `link/examples/controller` are the example.

Test without a board: `bin/figos sim --link` (the simulator is a device on the LAN: pair your host with it),
`bin/figos link test pair | check --app ID | run SCRIPT` (a fake device built from the firmware's own Link code, and the
conformance checks). The protocol is `link/SPEC.md`; a host in another language follows it and the vectors in
`link/vectors/`.

## An installable app (WebAssembly)

design/os/installable-apps.md describes the design. An app that installs without reflashing, in a sandbox: a fault (a write outside its memory, a bad pointer, a loop that
never returns) closes it with a notification and the device keeps running. Write it in C against one header,
`tools/wasm/figos_app.h` (ABI 1: a subset of the API above), build it with wasi-sdk, install it:

```bash
tools/wasm/get-wasi-sdk.sh                    # once: wasi-sdk 34 (an official release, checked) in ~/.figos-cache
tools/wasm/build.sh wasm-apps/tally/tally.c   # → wasm-apps/tally/tally.wasm
bin/figos sim --headless &                    # (or a window)
bin/figos install wasm-apps/tally/tally.wasm  # in the launcher and Settings › Apps; again: an update
bin/figos dev open tally
bin/figos uninstall tally                     # its data and settings go too
bin/figos install --target board wasm-apps/tally/tally.wasm   # over the cable (bin/figos-board serial running)
```

```c
#include "figos_app.h"
FIG_APP("tally", "Tally", "9BC2E5", "add");             // id (a-z 0-9 _ -, ≤ 15), name, seed, icon: the manifest
static int count;
FIG_EXPORT(start) void start(void) { fig_store_get(FIG_S("count"), &count, sizeof count); }   // at boot
FIG_EXPORT(enter) void enter(void) { fig_edge_button(FIG_S("Add"), FIG_I_ADD); }
FIG_EXPORT(edge_tap) void edge_tap(void) { count++; fig_store_put(FIG_S("count"), &count, sizeof count); }
FIG_EXPORT(draw) void draw(void)                        // 466 × 466 coordinates; colours and type only as roles
{
    char b[12]; int n = fig_itoa(count, b);
    fig_text(FIG_T_NUMERAL_EXTRA_LARGE, b, n, 233, 200, FIG_ALIGN_MIDDLE, FIG_C_ON_SURFACE, 1);
}
```

- The callbacks are exports, each optional: `start` (loaded at boot), `enter`, `step(dt)`, `draw`, `tap(x, y)`,
  `press(x, y, down)`, `drag(…)`, `top_press`, `frame(dt)` (background), `edge_tap`. One screen per app.
- Strings and buffers go as (pointer, length): `FIG_S("literal")`. The OS checks every range against the app's memory.
- A callback has 250 ms and 1.5 million instructions (about 250 ms on the board); its memory is 256 KB at most (64 KB
  to start); its stack 8 KB. Keep computations short.
  `app stats ID` on the board's console: each callback's calls and time (µs, average and most).
- No libc I/O: string.h and math.h link from wasi-sdk's libc, printf doesn't (`fig_itoa`, `fig_log`).
- The rules above hold (colours from roles, type roles, never block, a still screen sends nothing, every screen in a
  scenario). A scenario installs it with `console app file PATH` (relative to tools/host); `tools/host/scenarios/
  p12-installed-apps.scn` is the example, with `wasm-apps/crash` (a deliberately bad app) to prove a fault closes only the app.

## What the simulator doesn't do yet

The real network in scenario runs (the HTTPS client is played by the scenario's `http` words; an app with its own
network client is played by its host extension, `tools/host/src/host_ext.h`; `bin/figos sim --net` builds esp_http_client over libcurl for the
interactive simulator), audio out/in (sounds are logged), the
board's real speed (the cost model estimates it: one scale for the Mac's drawing time, fitted to four board measurements with about 27 % error: design/os/performance.md, "The cost model"), other device
profiles than 466 × 466, 390 × 390 (T-Encoder Pro) and 240 × 240 round (CrowPanel). docs/known-issues.md lists the rest.

## The board

```bash
. ~/esp/esp-idf/export.sh && idf.py build    # ESP-IDF 5.5.2; the project is this repository (main/ registers the apps)
FIGOS_BOARD=crowpanel-1.28 idf.py -B build-crowpanel build   # the Elecrow CrowPanel 1.28 (its own sdkconfig, 16 MB layout)
FIGOS_BOARD=t-encoder-pro idf.py -B build-t-encoder-pro build # experimental LILYGO target
bin/figos-board flash --board t-encoder-pro   # 16 MB also fits CrowPanel: always name either model explicitly
bin/figos-board wifi                         # the board joins a network (Improv over USB; the password is asked, not shown)
bin/figos-board shot out.png                 # what was sent to the panel as a PNG (--fb: a frame drawn for it)
```

Internal RAM is the network's (Wi-Fi, a TLS handshake) and the panel's DMA bands: the frame loop logs it every 5 s
(`internal RAM free … (lowest …), DMA largest …`) and warns when the lowest falls under 30 KB; the console's `heap`
lists the largest blocks in use. Statics are internal RAM: `make test` budgets the OS's (`tools/static-ram.py host`),
`figos check` prints a board build's (`tools/static-ram.py elf`). Working buffers and task stacks that never run with
the cache off go in PSRAM (`heap_caps_calloc(…, MALLOC_CAP_SPIRAM)`, `xTaskCreatePinnedToCoreWithCaps`).

**Crashes, safe mode, resets** (docs/recovery.md; `sys/recovery.h`): every boot logs `recovery: boot: <why>`;
a panic or a watchdog inside an app's callback (its `on_start` too: the boot is watched) is blamed on that app (a
panic only when the core dump is whole, this firmware's and says the frame loop crashed), and an app blamed twice
without an hour of uptime between is turned off (quarantined: Settings › System turns it back on); four faulty boots in
a row start **safe mode** (no apps, no Wi-Fi, no Link: the recovery screen; also the bottom button 5 times within 3 s in
the first 10 s after boot, or the console's `safe`; unreadable settings too, never erased). Keep `on_start` short: it
has 3 s. **Holding the top button 10 s always turns the board off** (the PMU does it, whatever the firmware is doing), so
never ask the user to hold it that long; an app that records while the top button is held stops before 9 s. The console: `boot` (the record), `logs [N]` (the redacted log ring; over Link a host's `sys/logs`, once the
user allows it on the device), `coredump [info|erase]`, `crash panic|boot|app ID [hang] [start]|off` (tests), `reset network|appdata|factory
[cut STEP]`, `store` (the apps' store), `flash`, `i2c`, `rtc`, `flashbench`. `bin/figos-board coredump` fetches the last
core dump and decodes it with the ELF that was flashed (kept in `FIGOS_BOARD_DIR/elf/`); `bin/figos-board flash-id`.

Power (`core/pm.h`, design/os/power.md): with the screen on the OS holds the CPU at 240 MHz, no light sleep and Wi-Fi
without power save; with it off and nothing busy (sound, the mic, a Link transfer) the CPU drops to 80 MHz and sleeps
lightly between interrupts, Wi-Fi goes to modem sleep, the codecs and the IMU are off, and the frame loop sleeps until a
button, the touch line, an event or the next due time. A computer on the USB port keeps it out of light sleep (the
console works). The console: `power` (the state, light sleep since boot, the battery), `power log` (a line a minute and
at each lock and wake: battery mV and %, light-sleep share, each wake's latency), `power locks` (esp_pm's locks and time
per mode), `lock` (the screen off without the launcher). Setting `pm off` (and a restart): as before, to compare;
`pm.ps max`: Wi-Fi's max modem sleep. Never hold the SPI bus, an I2S channel or a lock of your own while idle.

## figOS inside another project

A product with its own apps can keep figOS as a git submodule (e.g. `firmware/figos`) and build its own ESP-IDF
project around it: its `CMakeLists.txt` sets `EXTRA_COMPONENT_DIRS` to `figos/components`, `figos/apps` (the reference
apps, if it wants them) and its own `apps`; its `main/` registers its apps. The tools work on that project with:

- `FIGOS_PROJECT=<its firmware folder>`: `bin/figos` looks for apps in its `apps/` and figOS's `apps/`, and `new app`
  writes and registers there;
- `FIGOS_HOST_DIR=<a folder>`: its own host scenarios (`scenarios/`), goldens (`golden/`) and build outputs (`build/`)
  for `bin/figos check` and `make test`;
- an app folder with a `host.mk` (included by `tools/host/Makefile`) chooses which of its sources the harness compiles,
  adds an extension (`tools/host/src/host_ext.h`: its own scenario words, a contact sheet, a report) and files to embed;
- `FIGOS_BOARD_DIR`: where `bin/figos-board`'s serial reader keeps its files;
- `FIGOS_BUILD_DIR`: `bin/figos`'s host build outputs (default `FIGOS_HOST_DIR/build`); `FIGOS_IDF_BUILD_DIR`: the
  ESP-IDF build folder `bin/figos-board flash` passes to `idf.py -B`.

An app there sees the public headers like any other. A product that needs the OS's own headers (the audio path, the raw
frame, the system's settings) adds them to its component's private include directories and includes `fig_os.h`.
Nothing in them is API.

A product usually wraps these variables in its own scripts, for example its own `bin/figos` that sets them and calls
figOS's.

### Working on figOS from a product

A product can let its build use a local checkout of figOS in place of its submodule, so that edits here reach the
product's build without a commit, a push and a submodule update. One way is a variable such as `FIGOS_PATH=/path/to/figos`
that the product's `CMakeLists.txt`, `tools/host/Makefile` and wrapper scripts read; build that variant in its own
folder so the submodule's build stays as it is. Without the variable everything uses the submodule. When the change is
done, commit and push here, then point the product's submodule at the new commit
(`git -C firmware/figos fetch && git -C firmware/figos checkout <commit>`, `git add firmware/figos`) and run the
product's tests without the override.

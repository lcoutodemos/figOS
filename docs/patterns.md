# Patterns

This page has the rules for putting [components](components.md) together into an app. They cover how the app is laid
out, how it moves, and what it shows when there is nothing to show, while it waits, and when something goes wrong. Each rule comes
from what the OS and the reference apps already do. Where two apps do it differently, the section says which is right
and why, with the file and line. [AGENTS.md](../AGENTS.md) is the API reference.

Read a rule as an instruction. **Do** and **Don't** lines are the short form. The reference app is the one to open when
you need to see the rule working.

## Contents

[App structure](#app-structure) ·
[Navigation and back](#navigation-and-back) ·
[Lists](#lists) ·
[The bottom action](#the-bottom-action) ·
[Dialog, confirmation, notification or toast](#dialog-confirmation-notification-or-toast) ·
[Destructive actions](#destructive-actions) ·
[Empty states](#empty-states) ·
[Loading](#loading) ·
[Errors, offline and stale data](#errors-offline-and-stale-data) ·
[Permissions](#permissions) ·
[Long-running work and the face](#long-running-work-and-the-face) ·
[Sound](#sound) ·
[Colour](#colour) ·
[Motion](#motion) ·
[Text](#text) ·
[Counts and progress](#counts-and-progress)

## App structure

- **One root screen.** `on_open` pushes it. If it is already on the stack, jump to the face first so the user never
  gets a second copy: `if (fig_nav_has(&MAIN)) fig_nav_jump(NULL); fig_nav_push(&MAIN, FIG_ENTER_PUSH);`. A notification
  tapped while the app is in front calls `on_open` too, which is when the check matters.
- **Pages are pushed from the content.** A row or a button on a screen pushes the next page with `FIG_ENTER_PUSH`, and
  the page leaves with a swipe right. The top bar never pushes a page.
- **One blind.** An app with choices or settings has one `FIG_SLOT_BLIND`. Its blind holds the choices first and
  Settings last, set apart, as `.settings_menu` (a submenu inside the blind). The button's label is the current choice
  ("San Francisco", "Focus") or the app's state when there is nothing to choose ("No Mac").
- **No blind when there is nothing to choose.** 2048 has no choices, so its top bar is a status (the score) and its one
  extra action, New game, is on the top button with an AlertDialog. Lamp and Orbit have no top bar.
- **Settings that need a whole screen** are pushed from a row in the content, never from the top bar.
- **The one exception is a tool blind.** When the app's blind is a tool blind (Notes' Quick note, the recording), the top
  bar holds no Settings. Settings then goes as the last row of the main list, set apart, and pushes a page. Notes is the
  only app that does this, and it is the only form of the exception.
- **The clock** shows only in time-related apps: `.time = true` and a `FIG_SLOT_TIME` in the bar.

**Do:** Pomodoro's shape. One screen, the phase as the blind button with TimeText beside it, the phases in the blind,
Settings last with a submenu per length.
**Don't:** a "⋯" button, a second capsule, a gear icon in the content that opens settings, settings in a slide-up sheet
or a list footer.

Reference: `apps/pomodoro` (the full pattern), `apps/weather` (places, then Settings), `apps/notes` (the tool blind
exception), `apps/tiles` (a status and no blind). design/round-shell/top-bar-pattern.md is the binding pattern.

## Navigation and back

- **Back is the OS's.** A swipe right from the left edge band (32 px in from the round edge) is always back. Under
  `FIG_SWIPE_BACK`, the default, a swipe right anywhere is back. There is no back button on any screen.
- **Use `FIG_SWIPE_CONTENT` only when the content moves sideways**: a pager, a map, a game board you swipe. The left edge
  band stays back there.
- **A horizontal control on a back screen claims only its own area** with `.swipe_claim` (a pill in a row, the carousel,
  the thermostat).
- **When a pushed page finishes its job, go back.** Timer's setting page starts the timer and calls `fig_nav_back()`
  (`set_start` in `apps/timer/timer.c`). A row picked in a sheet goes back too.
- **The top button is the app's only while one of its screens is on top.** Take it with `.top_press` or
  `.on_top_press` for the app's one quick action, and return true only when you used it: Notes starts a Quick note, 2048
  asks "New game?", Pomodoro starts and pauses. Returning false lets the OS go to the face.
- **A tap that opens something grows it out of what was tapped.** Call `fig_nav_open_from(x, y, r)` before the push
  (a tile's tap, a carousel's middle).

**Don't:** a ✕ or a "‹" in the corner, a page pushed from the top bar, an app that catches the swipe right to keep the
user in.

Reference: design/round-shell/nav-model.md, section 10.

## Lists

- **Every vertical list is a `fig_list_t`.** It gives the chord scaling, the fling, the scroll indicator, ScrollAway,
  the knob and the LEDs.
- **Item 0 is the ListHeader**: `FIG_LIST_HEADER_W` × `FIG_LIST_HEADER_H`, `r0` 0. Rows are `FIG_ROW_W` wide with
  `r0 = FIG_RADIUS_L`, and their height is `fig_button_height(&b, FIG_ROW_W)`. Reset with `FIG_LIST_PAD_TOP` and
  `FIG_LIST_PAD_BOTTOM`.
- **A row is one target.** The whole row takes the tap and the pressed layer. Two controls in one row are not allowed.
- **Only targets light up.** In `.press`, set `L->pressed = -1` when the item under the finger is a header, a
  sub-header or a fact (the template's `home_press`).
- **Radio rows**: the selected row is `FIG_BTN_TONAL` with `FIG_TRAIL_RADIO_ON`, the rest `FIG_BTN_CONTAINER` with
  `FIG_TRAIL_RADIO_OFF`.
- **The list's action is its footer** (`fig_list_footer`). The footer is the screen's EdgeButton, so the screen has no
  `.edge_action` as well.
- **Rebuild rows when what they show changes.** Keep a version counter and compare it in `.step`. Call `fig_list_reset`
  only when the number of rows or a row's height changes.
- **At most 48 items** (`FIG_LIST_MAX`). Notes caps its notes at 40 so the Link card, the empty row and Settings fit.

Reference: the template's home list, `apps/notes`, `apps/controller` (the deck, rebuilt on `deck_version`).

## The bottom action

- **A screen has at most one bottom action, and it is the EdgeButton.** Use, in this order: the screen's
  `.edge_action` and `.edge_tap`; a list's `fig_list_footer`; `fig_edge_button` by hand only for what those can't do.
- **Its label is one or two words, 11 characters at most.** Pick icon, label or both, and keep that form in every
  state. Start, Pause and Resume use labels alone.
- **No action now means no button.** `.edge_action` returns NULL. There is no disabled EdgeButton.
- **Filled for the action that moves the user forward** (Start, Pair, Allow). **Tonal** for a quieter one (Retry while
  connecting, Cancel), or when something brighter on screen is the action (Timer's pill sits over a tonal Start).
- **The fix for a problem screen is its EdgeButton.** A Link state's `st.action` (Retry, Wake, Pair, Allow) goes in
  `.edge_action`.

**Don't:** a wide pill or rectangle whose bottom reaches the last 50 px of the screen. `figos check` fails it.

Reference: `apps/pomodoro`, `apps/controller` (the fix per state), `apps/tiles` (an EdgeButton that exists only when the
game is over).

## Dialog, confirmation, notification or toast

Pick by what the user needs to do with the message.

| The user needs to | Use | Example |
| --- | --- | --- |
| answer before something happens | AlertDialog with confirm and dismiss | "Clear today?", "New game?" |
| read an error before going on, and maybe check something | AlertDialog with `.dismiss_only` | "Didn't hear back from your Mac" |
| pick one of three or more answers | AlertDialog with its own buttons | the power menu |
| see that the action they just took worked or failed | `fig_confirm_show(true/false, …)` | "Zero set", "No reading", "Not opened" |
| learn of an event while not looking at it | `fig_notify` | "Time's up", "Focus done" |
| read a short status on the screen without stopping, or undo | a toast drawn by the app | "Deleted · Undo" |
| see a lasting state at a glance | the top bar's status, or the screen itself | "Offline" |

- **An AlertDialog closes itself** after `.on_confirm` or `.on_dismiss` returns, unless the callback opened another
  dialog. A callback that shows a ConfirmationDialog replaces the alert.
- **A ConfirmationDialog's text is 31 bytes at most** and stays 4 s. Use it right after the user's tap, never for an
  event they didn't cause.
- **Notify only when the user isn't looking.** When the screen that shows the event is on top, show the result there
  (a ConfirmationDialog, the screen changing) and don't notify. The template does this
  (`on_frame` in `tools/figos/template/__name__.c`).
- **There is no toolkit toast.** Notes draws one (`draw_toast` in `apps/notes/notes.c`). It is a capsule in `surfaceContainerHigh` whose
  bottom edge is at y 408, the text in `FIG_TYPE_BODY_SMALL` up to 250 px wide and 2 lines, 28 px of padding at the sides
  and 12 above and below, a `fig_scrim` under it, faded in over 0.15 s and out over 0.3 s, shown 2 to 4 s. Use a toast
  only for a status that must not stop the user, or to carry Undo. A tap on it runs its action.

Reference: the template (all four), `apps/controller` (dismiss-only errors), `apps/notes` (the toast and Undo).

## Destructive actions

- **Ask first when the app can't bring it back**: data removed for good, a score lost, an action sent to another
  device. Use an AlertDialog whose title is the question and whose text says what will be lost, with a number when there
  is one ("3 finished sessions will be removed.", "This game's score, 1,204, won't be kept.").
- **Skip the question when nothing is lost.** 2048 starts a new game at once when the game is over or the score is 0
  (`apps/tiles/tiles.c:379`).
- **Undo after when the app can keep it for a few seconds and the action is quick and frequent.** Notes' × on a
  recording deletes it at once and keeps it 4 s behind a "Deleted · Undo" toast (`apps/notes/notes.c:416`).
- **Actions on another device ask first when the host marks them dangerous.** The Controller asks before an action
  whose deck entry has `confirm`, and the host checks the device's confirm (`apps/controller/controller.c:350`).
- **Never retry an action on your own** after `FIG_ERR_TIMEOUT`. The outcome is unknown. Say so and let the user check.

**Do:** the question as the title, the loss in the text, ✓ as the destructive answer.
**Don't:** delete saved data with no question and no undo.

Reference: the template ("Clear today?", "End this session?"), `apps/tiles`, `apps/notes`.

## Empty states

- **Say what will fill the screen and how.** "No notes yet" with "Tap Quick note and talk." names the action that ends
  the empty state.
- **A whole screen with nothing to show** uses the layout the Controller and Notes share. It has a disc of radius 36 in
  `primaryContainer` at (233, 136) with a 40 px icon in `onPrimaryContainer`, the title in `FIG_TYPE_TITLE_MEDIUM` at
  y 196 in `onSurface`, the body in `FIG_TYPE_BODY_MEDIUM`, 340 px wide and up to 4 lines, at y 238 in `onSurfaceVariant`,
  and the fix as the EdgeButton (`apps/controller/controller.c`, `apps/notes/notes.c`).
- **A list with no records keeps its other rows.** Notes shows its empty message as a row, so the Settings row and the
  top bar's Quick note stay where they are.
- **A complication with nothing to show returns `FIG_COMP_EMPTY`**, and the slot disappears.

**Don't:** sample data, placeholder rows, or a blank screen.

Reference: `apps/notes` (the empty row), `apps/controller` (No host, Not allowed, Not turned on).

## Loading

- **Every wait of more than about half a second shows the loading indicator** (`fig_loading.h`,
  [components.md](components.md#loading-indicator)), with words that say what is being waited for ("Joining Home",
  "Getting the weather"), never "Loading". Draw it as the screen's moving part (`.draw_moving` and a `.moving_box` from
  `fig_loading_box`), so only its box is sent.
- **First load with nothing to show**: the empty-state layout, with the indicator contained in place of the icon's disc
  and a title that says what is happening ("Connected", "Getting the deck…") (`apps/controller/controller.c`). A screen
  with its own layout puts it under its title (Weather: `FIG_LOADING_S` under "Getting the weather").
- **A link that is connecting**: `fig_link_status_draw` leaves its disc empty, and the screen's moving part puts the
  indicator there: `.draw_moving` calls `fig_link_status_moving`, `.moving_box` returns `fig_link_status_box`.
- **A step between two screens of a flow** (the phone has joined, the next code is coming): the indicator at
  `FIG_LOADING_M` with a title, for as long as the step takes (`sys/wifi_ui.c`).
- **A refresh with data on screen**: keep the data, and show no indicator. Put "Updating" where the status lives
  (Weather's Refresh row's secondary label).
- **Never block.** Start the request, return, and redraw when the callback comes.

Reference: `apps/controller` (the first load), `apps/weather` (the first fetch and refreshes), `sys/wifi_ui.c`.

## Errors, offline and stale data

- **Keep the old data on an error** and try again later with a backoff. Weather waits 60, 120, 300, then 600 s
  (`apps/weather/weather.c:127`).
- **Data from the network goes stale.** Decide how long a value stays true (Weather: 2 h) and show "--" past it, never
  an old value as if it were now. On a complication set `valid_until`, and the face does it for you
  (`apps/weather/weather.c:322`). On screen, say why: "Out of date" and the reason in `tertiary`.
- **Name the cause in plain words**: "No Wi-Fi", "It took too long", "The weather service had a problem".
- **With figOS Link, every state is its own screen** when the app can do nothing without the host (the Controller's states
  are no host, not allowed, not connected, loading, not turned on, and the deck). Use `fig_link_status` for the words and its `st.action` as the
  EdgeButton.
- **With figOS Link, a card goes above the content** when the app still works without the host (Notes' cached notes).
  Draw `fig_link_status_card` as a list row, shown while `fig_link_status_problem` is true.
- **Never write "Mac not connected" yourself.** The OS's words name the cause and its fix.
- **A timeout means the outcome is unknown.** Say "Didn't hear back from your Mac" and that it may have happened, in a
  dismiss-only AlertDialog.

Reference: `apps/weather` (the HTTPS client, "--" and `valid_until`), `apps/controller` (a screen per Link state),
`apps/notes` (the card).

## Permissions

- **Ask at the moment of use.** Notes asks for the microphone when the user first starts a Quick note.
- **Check, then ask, then continue.** If `fig_permission` isn't `FIG_PERM_ALLOWED`: when it is `FIG_PERM_DENIED`, say
  where to change it ("Microphone off in Settings › Apps") and stop; otherwise call `fig_permission_request` with a
  callback that does what the user asked once it is allowed (Notes opens the Quick note blind,
  `apps/notes/notes.c:384`).
- **The system draws the question** in the app's colours and remembers the answer. Don't draw your own.
- **Show the permission's state in Settings** as a row ("Allowed while you talk", "Not allowed: Settings › Apps", "Tap to
  allow"), and let a tap ask when the answer is still open.

Reference: `apps/notes` (`notes.c:391`, the settings row at `notes.c:1083`).

## Long-running work and the face

When the app runs something that outlives its screen (a timer, a session):

- **Keep the state and the end time.** Check `fig_now()` in `on_frame`, which runs whatever screen shows.
- **Ask to be woken** with `fig_wake_at(&APP, endsAt)` so `on_frame` runs at the end with the screen off.
- **Start an ongoing activity** while it runs, update its progress as it changes, end it when it stops.
- **Offer a complication** with `count_to` for a countdown, so the face writes the time each second with no call.
- **Offer a tile** with the state and one action (Start, Pause).
- **When it ends**, play the sound, and notify if the user isn't looking (see
  [Dialog, confirmation, notification or toast](#dialog-confirmation-notification-or-toast)). An alarm repeats louder with
  `fig_sfx_gain` until the user acts. On boards with vibration, alerts also follow the user's Vibration setting.
- **Keep the screen on only while needed**, with the condition every frame: `fig_screen_keep_on(&APP, running && left <= 10)`.

Reference: `apps/pomodoro`, `apps/timer`.

## Sound

- **Every tap that does something makes `FIG_SFX_CLICK` once.** A tap that does nothing is silent.
- **The OS makes the click** for the screen's `.edge_tap`, blind rows and the blind's handle, `fig_sheet_open` and
  `fig_sheet_tap`, the circular controls' detents and the pill's stops. Don't add another click there.
- **The app makes the click** for list rows and the list footer (`fig_list_hit`), its own drawn controls, a tile's
  `.tap` and `.on_button`, and the top button when it takes it.
- **Outcome sounds**: `FIG_SFX_SUCCESS` when something worked or finished, `FIG_SFX_FAILURE` when it didn't,
  `FIG_SFX_START` when something starts. Play them in the callback, since dialogs make no sound of their own.
- `FIG_SFX_ARMED` is the talk bar's. `FIG_SFX_NOTIFY` is the OS's for a notification. `FIG_SFX_ALARM` with
  `fig_sfx_gain` is for something that ended and needs the user.

Reference: the template, `apps/pomodoro` (`start_pause` says the click is made).

## Colour

- **Pick one of the six shipped seeds**: 0xD97757, 0xF3AE07, 0x9BC2E5, 0xFACD35, 0xE52B3F, 0xFA674F. Any other seed gets
  the nearest by hue. Write it in `.seed` and in `figos.json`.
- **Don't use `FIG_SEED_VIVID`.** No app in `apps/` uses it, because its containers read brown.
- **Colours only from `fig_theme()` and `fig_field()`.** The background is black. Draw nothing for it.
- **Semantic colours only when the colour means something**: `success` for done or reached (Tilt Maze's goal and a new
  best), `warning` for something the user must fix (the Link card and Notes' "can't save yet" card on
  `warningContainer`), `info` for a neutral notice. Never as decoration.
- **A colour field only where the look depends on it.** Level's cross pad is the one shipped screen with a field
  (`FIG_FIELD_PAD`). A light field costs AMOLED power that black doesn't.
- **Two sliders side by side** use `FIG_PILL_TONE_NEUTRAL` and `_QUIET`, so they differ in lightness and keep one hue.

Reference: `apps/playground` (Timer's seed, no fields), `apps/level` (the field).

## Motion

Pick the spring by what moves. Screen transitions are the OS's.

| What moves | Spring | Used by |
| --- | --- | --- |
| A thing coming into place or settling after a finger lets go: a blind opening, a value springing to its detent, a card sliding in | `FIG_SPRING_WEAR_EXPRESSIVE_DEFAULT_SPATIAL` | the blind, the pill, every circular control, notifications |
| A small part following the finger closely, or a nudge: a handle, the talk bar's slide, a squash | `FIG_SPRING_WEAR_EXPRESSIVE_FAST_SPATIAL` | the pill's edge, the talk bar, the text view's loupe |
| A long projected travel after a flick | `FIG_SPRING_WEAR_EXPRESSIVE_SLOW_SPATIAL` | the circular controls' long moves |
| A thing leaving or closing, a page snapping, text and layout that must not bounce | `FIG_SPRING_WEAR_STANDARD_DEFAULT_SPATIAL` (`_FAST_`, `_SLOW_` for shorter or longer) | the blind folding, Sample UI's pager, the text view's lines |
| A press or hold highlight | `FIG_SPRING_WEAR_FAST_EFFECTS` | every control's held state, the switch |
| A fade or a colour change | `FIG_SPRING_WEAR_DEFAULT_EFFECTS` (`_SLOW_` for a long fade) | the slice chart's highlight, the text view's handles |

In one line, the rule is this. Use a spatial spring for position and size and an effects spring for alpha and colour.
Use expressive when something arrives or is let go, and standard when it leaves or when overshoot would look wrong.

- Step springs in `.step`, read `s.value` in `.draw`. Never advance motion in `.draw`.
- Write no spring numbers. The lint warns on a literal spec.

## Text

- **One role per use:**

| Use | Role | Colour |
| --- | --- | --- |
| A big reading (a temperature, the time left) | `FIG_TYPE_NUMERAL_LARGE` (100 px); `_MEDIUM` (80) on a tile | `onSurface` |
| A circular control's numeral | `FIG_TYPE_NUMERAL_DISPLAY` (96), scaled | `onSurface` |
| A screen or list title | `FIG_TYPE_TITLE_MEDIUM` | `onSurface` / `onBackground` |
| A short status line under a reading ("Focus", "Partly cloudy") | `FIG_TYPE_TITLE_SMALL` | `onSurfaceVariant`, `tertiary` when it needs the user |
| A row's label, a button's label | `FIG_TYPE_LABEL_MEDIUM` | the container's content colour |
| A row's secondary line, a small column label | `FIG_TYPE_LABEL_SMALL`, `FIG_TYPE_BODY_SMALL` | `onSurfaceVariant` |
| A sentence of explanation | `FIG_TYPE_BODY_MEDIUM` | `onSurfaceVariant` |
| Text along the rim | `FIG_TYPE_ARC_*` (`_BOTTOM` at the bottom) | as the use |

- **Text that varies goes through `fig_text_layer`** with a width and `max_lines`. `fig_text` doesn't wrap or cut.
- **Text in a container uses `fig_text_fit`** with `FIG_PAD_*` padding to pick the largest role that fits, and
  `fig_text_mid` to centre it on its cap height (2048's tiles, `apps/tiles/tiles.c:221`).
- **Keep text inside the circle.** Lists do it for you. Elsewhere, centre it.
- **Write plain words**: what the thing is or what happened. "Didn't hear back from your Mac", "No notes yet".

## Counts and progress

- **A count on the launcher icon**: `.badge` returns it (0 for none). **On the top bar's button**: `.count`.
- **Progress on the launcher icon**: `.progress` returns 0 to 1, or below 0 for none.
- **On a complication**: 7 visible characters at most. Shorten numbers yourself (99+, 12.3k, 1h15), and write durations
  with `fig_comp_time`. Use `FIG_COMP_RANGED_VALUE` for a value between a min and a max.
- **Ongoing activity**: `.progress` 0 to 1, or below 0 for a turning arc when the end isn't known.
- **A ring on a screen**: a track in `track` and the progress in `primary`, `FIG_STROKE_RING` wide, moved only in whole
  seconds and whole pixels of its length, so a still screen sends nothing between changes (the template's session ring,
  `ring_draw` in `tools/figos/template/__name__.c`).
- **Say what the number is** beside it: "of 25 min", "3 today", "Level 3".

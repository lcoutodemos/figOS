// Meet: Google Meet BLE controller for the Chrome helper (google-meet / Meet Fob protocol).
// Three horizontal pages side by side (like Timer):
//   0  Mic / Call    Disconnected/Pairing, Connected/Waiting, Incoming Call Prompt (Yes/No),
//                    Calendar Alert (Dismiss), or Live/Muted hero disc (tap or top button to toggle)
//   1  Camera        Camera On/Off hero disc (tap or top button to toggle)
//   2  Reactions     3x3 grid of Google Meet's 9 reactions (indices 0..8)
//
// Swipe left/right between pages (FIG_SWIPE_CONTENT); swipe right on page 0 or from the left edge
// returns to the launcher/face. Pull down from the top bar (or tap its capsule) for the blind:
// page shortcuts, Pair BLE, and Settings (status, Keep screen on, Character sync).
#include "meet.h"
#include "meet_ble.h"
#include "meet_emoji.h"
#include "meet_fob_protocol.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"

static const char *TAG = "meet";

#define NPAGES 3
#define HERO_Y 224.0f
#define HERO_R 82.0f
#define PROMPT_BTN_Y 318.0f
#define PROMPT_BTN_R 54.0f
#define PROMPT_NO_X 152.0f
#define PROMPT_YES_X 314.0f
#define REACT_W 86.0f
#define REACT_H 72.0f
#define REACT_GAP_X 14.0f
#define REACT_GAP_Y 12.0f
#define REACT_TOP 108.0f

static const char *const PAGE_NAMES[NPAGES] = { "Mic", "Camera", "Reactions" };

typedef struct {
    meet_ble_state_t ble;
    uint32_t ble_seq;
    int page;
    fig_spring_t pg;
    fig_spring_t press_k;
    bool dragging;
    float drag0;
    int pressed_target;   // -1 none, 0 hero, 1 prompt-no, 2 prompt-yes, 10..18 react 0..8
    bool keep_on;
    bool declined_call;   // user tapped No on an active call prompt
    int ongoing_h;
    uint8_t last_notified_mode;
    int menu_ver;
    double flash_t;
    int flash_react;
} meet_state_t;

static meet_state_t *Mp;
#define M (*Mp)

static const fig_screen_t MEET_MAIN;
static const fig_menu_t MEET_BLIND;
static const fig_menu_t MEET_SETTINGS;

static bool in_call(void)
{
    return M.ble.connected &&
           (M.ble.mode == MEET_FOB_MODE_MEET || meet_fob_status_in_call(M.ble.status)) &&
           M.ble.mode != MEET_FOB_MODE_PROMPT &&
           M.ble.mode != MEET_FOB_MODE_CALENDAR;
}

static bool is_muted(void)
{
    return M.ble.status == MEET_FOB_STATUS_MUTED;
}

static void go_page(int p)
{
    if (p < 0) p = 0;
    if (p >= NPAGES) p = NPAGES - 1;
    M.page = p;
    fig_spring_to(&M.pg, (float)p);
    M.menu_ver++;
}

static void send_mute(void)
{
    meet_ble_send_cmd(MEET_FOB_CMD_MUTE_TAP);
    // Optimistic local toggle for crisp feedback when testing or on slow links
    if (M.ble.status == MEET_FOB_STATUS_LIVE) M.ble.status = MEET_FOB_STATUS_MUTED;
    else if (M.ble.status == MEET_FOB_STATUS_MUTED) M.ble.status = MEET_FOB_STATUS_LIVE;
    M.menu_ver++;
}

static bool hand_raised(void)
{
    return (M.ble.call_info.flags & MEET_FOB_CALL_FLAG_HAND_SELF) != 0;
}

static bool is_presenting(void)
{
    return (M.ble.call_info.flags & MEET_FOB_CALL_FLAG_PRESENTING) != 0;
}

static void send_hand(void)
{
    meet_ble_send_cmd(MEET_FOB_CMD_HAND_TAP);
    M.ble.call_info.flags ^= MEET_FOB_CALL_FLAG_HAND_SELF;
    M.menu_ver++;
}

static void send_camera(void)
{
    meet_ble_send_cmd(MEET_FOB_CMD_CAMERA_TAP);
    if (M.ble.camera == MEET_FOB_CAM_ON) M.ble.camera = MEET_FOB_CAM_OFF;
    else if (M.ble.camera == MEET_FOB_CAM_OFF) M.ble.camera = MEET_FOB_CAM_ON;
    M.menu_ver++;
}

static void send_prompt_yes(void)
{
    M.declined_call = false;
    M.ble.mode = MEET_FOB_MODE_MEET;
    if (!meet_fob_status_in_call(M.ble.status)) M.ble.status = MEET_FOB_STATUS_LIVE;
    meet_ble_send_cmd(MEET_FOB_CMD_MEET_YES);
    M.menu_ver++;
}

static void send_prompt_no(void)
{
    M.declined_call = true;
    M.ble.mode = MEET_FOB_MODE_FACE;
    meet_ble_send_cmd(MEET_FOB_CMD_MEET_NO);
    M.menu_ver++;
}

static void send_cal_dismiss(void)
{
    M.ble.mode = MEET_FOB_MODE_FACE;
    M.ble.cal_valid = false;
    meet_ble_send_cmd(MEET_FOB_CMD_CAL_DISMISS);
    M.menu_ver++;
}

// ===== Top bar & Blind =====

static const char *bar_label(void)
{
    if (!M.ble.connected) return M.ble.advertising ? "Pairing" : "Meet";
    if (M.ble.mode == MEET_FOB_MODE_PROMPT) return "Incoming";
    if (M.ble.mode == MEET_FOB_MODE_CALENDAR) return "Calendar";
    if (in_call()) return is_muted() ? "Muted" : "Live";
    return PAGE_NAMES[M.page];
}

static int bar_icon(void)
{
    if (M.ble.mode == MEET_FOB_MODE_CALENDAR) return FIG_ICON_SCHEDULE;
    if (in_call()) return is_muted() ? FIG_ICON_VOLUME_OFF : FIG_ICON_MIC;
    return FIG_ICON_GROUPS;
}

static const fig_top_bar_t *bar_now(void)
{
    static fig_top_bar_t b;
    b = (fig_top_bar_t){
        .n = 1,
        .slot = {
            {
                .kind = FIG_SLOT_BLIND,
                .icon = bar_icon(),
                .label = bar_label(),
                .menu = &MEET_BLIND,
            },
        },
    };
    return &b;
}

static int blind_count(void) { return 5; }
static int blind_ver(void) { return M.menu_ver; }
static void blind_item(int i, fig_menu_item_t *out)
{
    if (i == 0) {
        *out = (fig_menu_item_t){
            .label = "Mic",
            .sub = in_call() ? (is_muted() ? "Muted" : "Mic on") : "Call control",
            .icon = FIG_ICON_MIC,
            .kind = FIG_MENU_CHOICE,
            .checked = M.page == 0,
        };
    } else if (i == 1) {
        const char *sub = M.ble.camera == MEET_FOB_CAM_ON ? "On" :
                          M.ble.camera == MEET_FOB_CAM_OFF ? "Off" : "Toggle video";
        *out = (fig_menu_item_t){
            .label = "Camera",
            .sub = sub,
            .icon = FIG_ICON_CENTER_FOCUS,
            .kind = FIG_MENU_CHOICE,
            .checked = M.page == 1,
        };
    } else if (i == 2) {
        *out = (fig_menu_item_t){
            .label = "Reactions",
            .sub = "9 Meet reactions",
            .icon = FIG_ICON_GROUPS,
            .kind = FIG_MENU_CHOICE,
            .checked = M.page == 2,
        };
    } else if (i == 3) {
        *out = (fig_menu_item_t){
            .label = "Raise hand",
            .sub = hand_raised() ? "Hand is up" : "Tap to raise",
            .icon = FIG_ICON_NOTIFICATIONS,
            .kind = FIG_MENU_SWITCH,
            .on = hand_raised(),
            .apart = true,
        };
    } else {
        *out = (fig_menu_item_t){
            .label = "Pair BLE",
            .sub = M.ble.connected ? "Connected to Chrome" : "Advertise as Meet Fob",
            .icon = FIG_ICON_DEVICES,
            .kind = FIG_MENU_ACTION,
        };
    }
}
static void blind_pick(int i)
{
    if (i >= 0 && i < NPAGES) {
        go_page(i);
    } else if (i == 3) {
        send_hand();
    } else if (i == 4) {
        meet_ble_restart_adv();
        fig_confirm_show(true, M.ble.connected ? "Already paired" : "Advertising", &MEET_APP);
    }
}

static char set_people_buf[40];
static int set_count(void) { return 5; }
static void set_item(int i, fig_menu_item_t *out)
{
    if (i == 0) {
        *out = (fig_menu_item_t){
            .label = "Meeting",
            .sub = M.ble.call_info.title[0] ? M.ble.call_info.title : "No active call",
            .icon = FIG_ICON_GROUPS,
            .kind = FIG_MENU_INFO,
        };
    } else if (i == 1) {
        *out = (fig_menu_item_t){
            .label = "Speaking",
            .sub = M.ble.call_info.speaker[0] ? M.ble.call_info.speaker : "No one",
            .icon = FIG_ICON_MIC,
            .kind = FIG_MENU_INFO,
        };
    } else if (i == 2) {
        if (M.ble.call_info.participants > 0) {
            snprintf(set_people_buf, sizeof set_people_buf, "%u in call%s",
                     (unsigned)M.ble.call_info.participants,
                     is_presenting() ? " · Presenting" : "");
        } else {
            snprintf(set_people_buf, sizeof set_people_buf, "—");
        }
        *out = (fig_menu_item_t){
            .label = "Participants",
            .sub = set_people_buf,
            .icon = FIG_ICON_INFO,
            .kind = FIG_MENU_INFO,
        };
    } else if (i == 3) {
        *out = (fig_menu_item_t){
            .label = "Status",
            .sub = M.ble.connected ? "Connected · BLE" : (M.ble.advertising ? "Advertising" : "Off"),
            .icon = FIG_ICON_DEVICES,
            .kind = FIG_MENU_INFO,
        };
    } else {
        *out = (fig_menu_item_t){
            .label = "Keep screen on",
            .sub = "While in a call",
            .icon = FIG_ICON_LIGHT_MODE,
            .kind = FIG_MENU_SWITCH,
            .on = M.keep_on,
        };
    }
}
static void set_pick(int i)
{
    if (i == 4) {
        M.keep_on = !M.keep_on;
        fig_settings_set(&MEET_APP, "keep_on", M.keep_on ? "1" : "0");
        M.menu_ver++;
    }
}
static const fig_menu_t MEET_SETTINGS = {
    .app = &MEET_APP,
    .title = "Settings",
    .count = set_count,
    .item = set_item,
    .pick = set_pick,
    .version = blind_ver,
};

static const fig_menu_t MEET_BLIND = {
    .app = &MEET_APP,
    .title = "Meet",
    .count = blind_count,
    .item = blind_item,
    .pick = blind_pick,
    .version = blind_ver,
    .settings_menu = &MEET_SETTINGS,
};

// ===== Drawing helpers =====

static void draw_slash(const fig_xf_t *f, float cx, float cy, float half, fig_color_t c, float a)
{
    fig_gfx_line(FIG_X(f, cx - half), FIG_Y(f, cy - half),
                 FIG_X(f, cx + half), FIG_Y(f, cy + half),
                 FIG_STROKE_MARK * f->k, c, a);
}

static void draw_page_mic(const fig_xf_t *f, float a)
{
    const fig_theme_t *th = fig_theme();

    // 1. Calendar alert
    if (M.ble.connected && M.ble.mode == MEET_FOB_MODE_CALENDAR) {
        fig_circle(f, FIG_REF_C, 136.0f, 36.0f, th->warningContainer, a);
        fig_icon(f, FIG_ICON_SCHEDULE, FIG_REF_C, 136.0f, FIG_ICON_SIZE_L, th->onWarningContainer, a);
        const char *title = M.ble.cal.title[0] ? M.ble.cal.title : "Upcoming event";
        fig_text_c(&FIG_TYPE_TITLE_MEDIUM, title, f, FIG_REF_C, 192.0f, th->onSurface, a);
        char sub[32];
        if (M.ble.cal.minutes < 0) snprintf(sub, sizeof sub, "Calendar alert");
        else if (M.ble.cal.minutes == 0) snprintf(sub, sizeof sub, "Starting now");
        else snprintf(sub, sizeof sub, "In %d min", (int)M.ble.cal.minutes);
        fig_text_c(&FIG_TYPE_BODY_MEDIUM, sub, f, FIG_REF_C, 240.0f, th->warning, a);
        return;
    }

    // 2. Incoming Meet call prompt (Yes / No)
    if (M.ble.connected && M.ble.mode == MEET_FOB_MODE_PROMPT) {
        fig_circle(f, FIG_REF_C, 128.0f, 36.0f, th->successContainer, a);
        fig_icon(f, FIG_ICON_GROUPS, FIG_REF_C, 128.0f, FIG_ICON_SIZE_L, th->onSuccessContainer, a);
        fig_text_c(&FIG_TYPE_TITLE_MEDIUM, "Google Meet", f, FIG_REF_C, 180.0f, th->onSurface, a);
        fig_text_c(&FIG_TYPE_BODY_MEDIUM, "Use call controls?", f, FIG_REF_C, 224.0f, th->onSurfaceVariant, a);

        // No button (left)
        fig_circle(f, PROMPT_NO_X, PROMPT_BTN_Y, PROMPT_BTN_R, th->surfaceContainer, a);
        if (M.pressed_target == 1) {
            fig_circle(f, PROMPT_NO_X, PROMPT_BTN_Y, PROMPT_BTN_R, th->onSurface, a * FIG_STATE_PRESSED);
        }
        fig_icon(f, FIG_ICON_CLOSE, PROMPT_NO_X, PROMPT_BTN_Y, FIG_ICON_SIZE_L, th->onSurface, a);

        // Yes button (right)
        fig_circle(f, PROMPT_YES_X, PROMPT_BTN_Y, PROMPT_BTN_R, th->success, a);
        if (M.pressed_target == 2) {
            fig_circle(f, PROMPT_YES_X, PROMPT_BTN_Y, PROMPT_BTN_R, th->onSuccess, a * FIG_STATE_PRESSED);
        }
        fig_icon(f, FIG_ICON_CHECK, PROMPT_YES_X, PROMPT_BTN_Y, FIG_ICON_SIZE_L, th->onSuccess, a);
        return;
    }

    // 3. In a live call: meeting header + big tactile mute/unmute hero disc + live speaker
    if (in_call()) {
        bool muted = is_muted();
        fig_color_t bg = muted ? th->error : th->success;
        fig_color_t fg = muted ? th->onError : th->onSuccess;
        fig_color_t ring = muted ? th->errorContainer : th->successContainer;
        float r = HERO_R * M.press_k.value;

        // Meeting title & participant count above the hero disc
        if (M.ble.call_info.title[0] || M.ble.call_info.participants > 0) {
            char hdr[48];
            if (M.ble.call_info.title[0] && M.ble.call_info.participants > 0) {
                snprintf(hdr, sizeof hdr, "%.18s · %u", M.ble.call_info.title, (unsigned)M.ble.call_info.participants);
            } else if (M.ble.call_info.title[0]) {
                snprintf(hdr, sizeof hdr, "%.22s", M.ble.call_info.title);
            } else {
                snprintf(hdr, sizeof hdr, "%u in call", (unsigned)M.ble.call_info.participants);
            }
            fig_text_c(&FIG_TYPE_BODY_SMALL, hdr, f, FIG_REF_C, 82.0f, th->onSurfaceVariant, a);
        }

        fig_circle(f, FIG_REF_C, HERO_Y, r + FIG_SPACE_S, ring, a);
        fig_circle(f, FIG_REF_C, HERO_Y, r, bg, a);
        if (M.pressed_target == 0) {
            fig_circle(f, FIG_REF_C, HERO_Y, r, fg, a * FIG_STATE_PRESSED);
        }
        fig_icon(f, FIG_ICON_MIC, FIG_REF_C, HERO_Y, FIG_ICON_SIZE_XL, fg, a);
        if (muted) draw_slash(f, FIG_REF_C, HERO_Y, 26.0f, fg, a);

        fig_text_c(&FIG_TYPE_TITLE_MEDIUM, muted ? "Muted" : "Mic on", f, FIG_REF_C, 328.0f, th->onSurface, a);
        char sub[48];
        fig_color_t sub_col = th->onSurfaceVariant;
        if (M.ble.call_info.speaker[0]) {
            snprintf(sub, sizeof sub, "%s talking", M.ble.call_info.speaker);
            sub_col = th->primary;
        } else if (hand_raised()) {
            snprintf(sub, sizeof sub, "Hand raised");
            sub_col = th->warning;
        } else if (is_presenting()) {
            snprintf(sub, sizeof sub, "Presenting");
            sub_col = th->info;
        } else {
            snprintf(sub, sizeof sub, "%s", muted ? "Tap to unmute" : "Tap to mute");
        }
        fig_text_c(&FIG_TYPE_BODY_SMALL, sub, f, FIG_REF_C, 368.0f, sub_col, a);
        return;
    }

    // 4. Empty / waiting / disconnected state (matches Controller / Notes empty-state layout)
    fig_color_t disc = M.ble.connected ? th->primaryContainer : th->infoContainer;
    fig_color_t ink = M.ble.connected ? th->onPrimaryContainer : th->onInfoContainer;
    fig_circle(f, FIG_REF_C, 136.0f, 36.0f, disc, a);
    fig_icon(f, FIG_ICON_GROUPS, FIG_REF_C, 136.0f, FIG_ICON_SIZE_L, ink, a);
    fig_text_c(&FIG_TYPE_TITLE_MEDIUM, M.ble.connected ? "Ready for Meet" : "Meet Fob", f, FIG_REF_C, 196.0f, th->onSurface, a);
    fig_text_c(&FIG_TYPE_BODY_MEDIUM,
               M.ble.connected ? "Join a call in Chrome" : "Connect in Chrome helper",
               f, FIG_REF_C, 244.0f, th->onSurfaceVariant, a);
    if (!M.ble.connected) {
        fig_text_c(&FIG_TYPE_BODY_SMALL, M.ble.advertising ? "Advertising via BLE" : "Tap Pair to advertise",
                   f, FIG_REF_C, 282.0f, th->info, a);
    }
}

static void draw_page_camera(const fig_xf_t *f, float a)
{
    const fig_theme_t *th = fig_theme();
    bool on = M.ble.camera == MEET_FOB_CAM_ON;
    bool off = M.ble.camera == MEET_FOB_CAM_OFF;
    fig_color_t bg = on ? th->primaryContainer : (off ? th->errorContainer : th->surfaceContainer);
    fig_color_t fg = on ? th->onPrimaryContainer : (off ? th->onErrorContainer : th->onSurface);
    float r = HERO_R * M.press_k.value;

    fig_circle(f, FIG_REF_C, HERO_Y, r, bg, a);
    if (M.pressed_target == 0) {
        fig_circle(f, FIG_REF_C, HERO_Y, r, fg, a * FIG_STATE_PRESSED);
    }
    fig_icon(f, FIG_ICON_CENTER_FOCUS, FIG_REF_C, HERO_Y, FIG_ICON_SIZE_XL, fg, a);
    if (off) draw_slash(f, FIG_REF_C, HERO_Y, 26.0f, fg, a);

    const char *title = on ? "Camera on" : (off ? "Camera off" : "Camera");
    const char *sub = !M.ble.connected ? "Connect Chrome helper" : (on ? "Tap to turn off" : "Tap to turn on");
    fig_text_c(&FIG_TYPE_TITLE_MEDIUM, title, f, FIG_REF_C, 332.0f, th->onSurface, a);
    fig_text_c(&FIG_TYPE_BODY_SMALL, sub, f, FIG_REF_C, 372.0f, th->onSurfaceVariant, a);
}

static void react_rect(int idx, float *x, float *y)
{
    int col = idx % 3, row = idx / 3;
    float total_w = 3.0f * REACT_W + 2.0f * REACT_GAP_X;
    float x0 = FIG_REF_C - total_w * 0.5f;
    *x = x0 + col * (REACT_W + REACT_GAP_X);
    *y = REACT_TOP + row * (REACT_H + REACT_GAP_Y);
}

static void draw_page_reactions(const fig_xf_t *f, float a)
{
    const fig_theme_t *th = fig_theme();
    bool flash = (fig_now() - M.flash_t) < 0.35;
    for (int i = 0; i < (int)MEET_FOB_REACT_COUNT; i++) {
        float x, y;
        react_rect(i, &x, &y);
        bool lit = flash && M.flash_react == i;
        fig_color_t bg = lit ? th->primaryContainer : th->surfaceContainer;
        fig_color_t fg = lit ? th->onPrimaryContainer : th->onSurface;
        fig_rrect(f, x, y, REACT_W, REACT_H, FIG_RADIUS_M, bg, a);
        if (M.pressed_target == 10 + i) {
            fig_rrect(f, x, y, REACT_W, REACT_H, FIG_RADIUS_M, fg, a * FIG_STATE_PRESSED);
        }
        fig_app_icon_art(f, a, meet_emoji_icon(i), x + REACT_W * 0.5f, y + REACT_H * 0.5f, 40.0f, 1.0f);
    }
    fig_text_c(&FIG_TYPE_BODY_SMALL, M.ble.connected ? "Tap to react" : "Connect Chrome helper",
               f, FIG_REF_C, 368.0f, th->onSurfaceVariant, a);
}

// ===== Main screen callbacks =====

static const char *m_edge(int *icon, bool *tonal)
{
    if (M.page != 0) return NULL;
    if (M.ble.connected && M.ble.mode == MEET_FOB_MODE_CALENDAR) {
        *icon = -1;
        *tonal = true;
        return "Dismiss";
    }
    if (!M.ble.connected) {
        *icon = -1;
        *tonal = false;
        return "Pair";
    }
    if (M.declined_call && meet_fob_status_in_call(M.ble.status)) {
        *icon = -1;
        *tonal = false;
        return "Controls";
    }
    return NULL;
}

static void m_edge_tap(void)
{
    if (M.page != 0) return;
    if (M.ble.connected && M.ble.mode == MEET_FOB_MODE_CALENDAR) {
        send_cal_dismiss();
        return;
    }
    if (!M.ble.connected) {
        meet_ble_restart_adv();
        fig_confirm_show(true, "Advertising", &MEET_APP);
        return;
    }
    if (M.declined_call && meet_fob_status_in_call(M.ble.status)) {
        send_prompt_yes();
    }
}

static void m_enter(void)
{
    fig_spring_init(&M.pg, (float)M.page, FIG_SPRING_WEAR_STANDARD_DEFAULT_SPATIAL, 0.001f);
    fig_spring_init(&M.press_k, 1.0f, FIG_SPRING_WEAR_EXPRESSIVE_FAST_SPATIAL, 0.001f);
    M.dragging = false;
    M.pressed_target = -1;
}

static void m_step(float dt)
{
    if (!M.dragging) fig_spring_step(&M.pg, dt);
    fig_spring_step(&M.press_k, dt);
}

static void m_draw(const fig_xf_t *f, float a)
{
    float p = M.pg.value;
    for (int i = 0; i < NPAGES; i++) {
        float d = (float)i - p;
        if (fabsf(d) >= 1.0f) continue;
        float pa = a * (1.0f - fabsf(d) * 0.6f);
        fig_xf_t pf = fig_xf_in(f, (fig_xf_t){ 1.0f, d * FIG_REF_W, 0.0f });
        if (i == 0) draw_page_mic(&pf, pa);
        else if (i == 1) draw_page_camera(&pf, pa);
        else draw_page_reactions(&pf, pa);
    }
    // Show page dots at 6 o'clock when no EdgeButton occupies the bottom edge
    int dummy_icon = -1;
    bool dummy_tonal = false;
    if (!m_edge(&dummy_icon, &dummy_tonal)) {
        fig_page_indicator(f, a, NPAGES, p);
    }
}

static int hit_target(float x, float y)
{
    if (M.page == 0) {
        if (M.ble.connected && M.ble.mode == MEET_FOB_MODE_PROMPT) {
            float dxn = x - PROMPT_NO_X, dyn = y - PROMPT_BTN_Y;
            if (dxn * dxn + dyn * dyn <= (PROMPT_BTN_R + FIG_SPACE_S) * (PROMPT_BTN_R + FIG_SPACE_S)) return 1;
            float dxy = x - PROMPT_YES_X, dyy = y - PROMPT_BTN_Y;
            if (dxy * dxy + dyy * dyy <= (PROMPT_BTN_R + FIG_SPACE_S) * (PROMPT_BTN_R + FIG_SPACE_S)) return 2;
            return -1;
        }
        if (in_call()) {
            float dx = x - FIG_REF_C, dy = y - HERO_Y;
            if (dx * dx + dy * dy <= (HERO_R + FIG_SPACE_M) * (HERO_R + FIG_SPACE_M)) return 0;
        }
        return -1;
    }
    if (M.page == 1) {
        float dx = x - FIG_REF_C, dy = y - HERO_Y;
        if (dx * dx + dy * dy <= (HERO_R + FIG_SPACE_M) * (HERO_R + FIG_SPACE_M)) return 0;
        return -1;
    }
    for (int i = 0; i < (int)MEET_FOB_REACT_COUNT; i++) {
        float rx, ry;
        react_rect(i, &rx, &ry);
        if (x >= rx && x <= rx + REACT_W && y >= ry && y <= ry + REACT_H) return 10 + i;
    }
    return -1;
}

static void m_press(float x, float y, bool down)
{
    if (down) {
        M.pressed_target = hit_target(x, y);
        fig_spring_to(&M.press_k, M.pressed_target == 0 ? 0.94f : 1.0f);
    } else {
        M.pressed_target = -1;
        fig_spring_to(&M.press_k, 1.0f);
    }
}

static void m_tap(float x, float y)
{
    int t = hit_target(x, y);
    if (t < 0) return;
    fig_sfx(FIG_SFX_CLICK);
    if (t == 0 && M.page == 0 && in_call()) {
        send_mute();
    } else if (t == 0 && M.page == 1) {
        send_camera();
    } else if (t == 1) {
        send_prompt_no();
    } else if (t == 2) {
        send_prompt_yes();
    } else if (t >= 10 && t < 10 + (int)MEET_FOB_REACT_COUNT) {
        int idx = t - 10;
        meet_ble_send_cmd(meet_fob_cmd_react((uint8_t)idx));
        M.flash_react = idx;
        M.flash_t = fig_now();
    }
}

static bool m_drag(int phase, int axis, float dx, float dy, float v)
{
    (void)dy;
    if (axis != 0) return false;
    if (phase == FIG_DRAG_BEGIN) {
        // Swipe right on page 0 hands off to figOS back gesture
        if (M.page == 0 && dx > 0) return false;
        M.dragging = true;
        M.drag0 = M.pg.value;
        M.pressed_target = -1;
        fig_spring_to(&M.press_k, 1.0f);
        return true;
    }
    if (!M.dragging) return false;
    if (phase == FIG_DRAG_MOVE) {
        float p = M.drag0 - dx / FIG_REF_W;
        if (p < 0.0f) p *= 0.25f;
        if (p > (float)(NPAGES - 1)) p = (float)(NPAGES - 1) + (p - (float)(NPAGES - 1)) * 0.25f;
        fig_spring_snap(&M.pg, p);
        return true;
    }
    M.dragging = false;
    int to = M.page;
    if (v < -400.0f || M.pg.value > M.page + 0.35f) to = M.page + 1;
    else if (v > 400.0f || M.pg.value < M.page - 0.35f) to = M.page - 1;
    go_page(to);
    return true;
}

static bool m_top_press(void)
{
    if (M.page == 0 && in_call()) {
        fig_sfx(FIG_SFX_CLICK);
        send_mute();
        return true;
    }
    if (M.page == 1 && M.ble.connected) {
        fig_sfx(FIG_SFX_CLICK);
        send_camera();
        return true;
    }
    return false;
}

static bool m_rotary(int detents)
{
    if (detents == 0) return false;
    go_page(M.page + (detents > 0 ? 1 : -1));
    return true;
}

static const fig_screen_t MEET_MAIN = {
    .name = "meet",
    .app = &MEET_APP,
    .time = false,
    .enter = m_enter,
    .step = m_step,
    .draw = m_draw,
    .press = m_press,
    .tap = m_tap,
    .drag = m_drag,
    .top_press = m_top_press,
    .top_bar = bar_now,
    .edge_action = m_edge,
    .edge_tap = m_edge_tap,
    .rotary = m_rotary,
    .swipe = FIG_SWIPE_CONTENT,
};

// ===== Tile =====

static void tile_draw(const fig_xf_t *f, float a)
{
    const fig_theme_t *th = fig_theme();
    if (in_call()) {
        bool muted = is_muted();
        fig_circle(f, FIG_REF_C, 194.0f, 44.0f, muted ? th->error : th->success, a);
        fig_icon(f, FIG_ICON_MIC, FIG_REF_C, 194.0f, FIG_ICON_SIZE_L, muted ? th->onError : th->onSuccess, a);
        if (muted) draw_slash(f, FIG_REF_C, 194.0f, 18.0f, th->onError, a);
        fig_text_c(&FIG_TYPE_TITLE_MEDIUM, muted ? "Muted" : "Mic on", f, FIG_REF_C, 256.0f, th->onSurface, a);
        if (M.ble.call_info.speaker[0]) {
            char spk[44];
            snprintf(spk, sizeof spk, "%s talking", M.ble.call_info.speaker);
            fig_text_c(&FIG_TYPE_BODY_SMALL, spk, f, FIG_REF_C, 298.0f, th->primary, a);
        }
    } else {
        fig_circle(f, FIG_REF_C, 194.0f, 44.0f, M.ble.connected ? th->primaryContainer : th->infoContainer, a);
        fig_icon(f, FIG_ICON_GROUPS, FIG_REF_C, 194.0f, FIG_ICON_SIZE_L,
                 M.ble.connected ? th->onPrimaryContainer : th->onInfoContainer, a);
        fig_text_c(&FIG_TYPE_TITLE_MEDIUM, M.ble.connected ? "Connected" : "Not paired",
                   f, FIG_REF_C, 256.0f, th->onSurface, a);
    }
}

static const char *tile_button(int *icon)
{
    *icon = -1;
    if (in_call()) return is_muted() ? "Unmute" : "Mute";
    return "Open";
}

static void open_meet(void *ctx)
{
    (void)ctx;
    if (fig_nav_has(&MEET_MAIN)) fig_nav_jump(NULL);
    fig_nav_push(&MEET_MAIN, FIG_ENTER_PUSH);
}

static void tile_on_button(void)
{
    fig_sfx(FIG_SFX_CLICK);
    if (in_call()) {
        send_mute();
    } else {
        fig_nav_open_from(FIG_REF_C, 400.0f, 56.0f);
        open_meet(NULL);
    }
}

static const fig_tile_t MEET_TILE = {
    .draw = tile_draw,
    .button = tile_button,
    .on_button = tile_on_button,
};

// ===== Lifecycle & Console =====

static void on_open(void)
{
    open_meet(NULL);
}

static void on_frame(float dt)
{
    (void)dt;
    if (!Mp) return;

    meet_ble_state_t snap;
    if (meet_ble_poll(&snap, &M.ble_seq)) {
        uint8_t prev_mode = M.ble.mode;
        M.ble = snap;
        M.menu_ver++;

        if (snap.mode != MEET_FOB_MODE_FACE) M.declined_call = false;

        // Notify when a call prompt or calendar alert arrives while Meet is not open
        bool on_top = fig_nav_has(&MEET_MAIN);
        if (!on_top && snap.mode != prev_mode) {
            if (snap.mode == MEET_FOB_MODE_PROMPT) {
                fig_notify(&MEET_APP, "Google Meet", "Call active in Chrome", open_meet, NULL);
            } else if (snap.mode == MEET_FOB_MODE_CALENDAR) {
                const char *t = snap.cal.title[0] ? snap.cal.title : "Upcoming event";
                fig_notify(&MEET_APP, "Calendar", t, open_meet, NULL);
            }
        }
        if (on_top && (snap.mode == MEET_FOB_MODE_PROMPT || snap.mode == MEET_FOB_MODE_CALENDAR)) {
            go_page(0);
        }
    }

    // Ongoing activity on the watch face while in a call
    bool call = in_call();
    if (call) {
        char st[48];
        if (M.ble.call_info.speaker[0]) snprintf(st, sizeof st, "%s talking", M.ble.call_info.speaker);
        else snprintf(st, sizeof st, "%s", is_muted() ? "Meet · Muted" : "Meet · Mic on");
        if (M.ongoing_h < 0) {
            M.ongoing_h = fig_ongoing_start(&MEET_APP, &(fig_ongoing_t){
                .icon = FIG_ICON_MIC,
                .progress = -1.0f,
                .status = st,
            });
        } else {
            fig_ongoing_update(M.ongoing_h, -1.0f, st);
        }
    } else if (M.ongoing_h >= 0) {
        fig_ongoing_end(M.ongoing_h);
        M.ongoing_h = -1;
    }

    fig_screen_keep_on(&MEET_APP, M.keep_on && call);
}

static void cmd_meet(const char *a, const char *b)
{
    if (!a || !Mp) return;
    if (!strcmp(a, "connect")) {
        meet_ble_inject_conn(true);
    } else if (!strcmp(a, "disconnect")) {
        meet_ble_inject_conn(false);
    } else if (!strcmp(a, "prompt")) {
        meet_ble_inject_status(MEET_FOB_STATUS_LIVE, MEET_FOB_CAM_ON, MEET_FOB_MODE_PROMPT, M.ble.character);
    } else if (!strcmp(a, "live")) {
        uint8_t cam = (b && !strcmp(b, "cam_off")) ? MEET_FOB_CAM_OFF : MEET_FOB_CAM_ON;
        meet_ble_inject_status(MEET_FOB_STATUS_LIVE, cam, MEET_FOB_MODE_MEET, M.ble.character);
    } else if (!strcmp(a, "muted")) {
        uint8_t cam = (b && !strcmp(b, "cam_off")) ? MEET_FOB_CAM_OFF : MEET_FOB_CAM_ON;
        meet_ble_inject_status(MEET_FOB_STATUS_MUTED, cam, MEET_FOB_MODE_MEET, M.ble.character);
    } else if (!strncmp(a, "cal", 3)) {
        const char *title = b;
        if (!title && a[3] == ' ' && a[4]) title = a + 4;
        meet_ble_inject_calendar(5, title ? title : "Design Sync");
    } else if (!strncmp(a, "talk", 4)) {
        const char *spk = b ? b : (a[4] == ' ' ? a + 5 : "Alex");
        meet_ble_inject_call_info(spk, "Design Sync", 6, M.ble.call_info.flags);
    } else if (!strncmp(a, "page", 4)) {
        const char *pstr = b ? b : (a[4] == ' ' ? a + 5 : "0");
        go_page(atoi(pstr));
        fig_spring_snap(&M.pg, (float)M.page);
    }
}

static void on_start(void)
{
    Mp = heap_caps_calloc(1, sizeof *Mp, MALLOC_CAP_SPIRAM);
    if (!Mp) return;
    M.ongoing_h = -1;
    M.pressed_target = -1;
    M.flash_react = -1;
    M.flash_t = -10.0;

    char buf[8];
    M.keep_on = fig_settings_get(&MEET_APP, "keep_on", buf, sizeof buf) ? (atoi(buf) != 0) : true;

    meet_ble_start(MEET_FOB_CHAR_LUMA);
    fig_console_add("meet", cmd_meet);
    ESP_LOGI(TAG, "Meet app started (BLE peripheral ready)");
}

const fig_app_t MEET_APP = {
    .id = "meet",
    .name = "Meet",
    .icon = FIG_ICON_GROUPS,
    .seed = 0x34A853,
    .on_start = on_start,
    .on_frame = on_frame,
    .on_open = on_open,
    .tile = &MEET_TILE,
};

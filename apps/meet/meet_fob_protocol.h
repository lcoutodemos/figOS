/**
 * @file meet_fob_protocol.h
 * @brief Shared Meet fob GATT bytes, USB IDs, and status helpers.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MEET_FOB_DEVICE_NAME "Meet Fob"

/** Custom GATT, not BLE HID. Chrome helper talks to this service. */
#define MEET_FOB_SVC_UUID "7e4d6565-7446-6f62-a001-000000000001"
#define MEET_FOB_CMD_UUID "7e4d6565-7446-6f62-a001-000000000002"
#define MEET_FOB_STATUS_UUID "7e4d6565-7446-6f62-a001-000000000003"
#define MEET_FOB_INFO_UUID "7e4d6565-7446-6f62-a001-000000000004"
#define MEET_FOB_CONFIG_UUID "7e4d6565-7446-6f62-a001-000000000005"
#define MEET_FOB_OTA_CTRL_UUID "7e4d6565-7446-6f62-a001-000000000006"
#define MEET_FOB_OTA_DATA_UUID "7e4d6565-7446-6f62-a001-000000000007"
#define MEET_FOB_CAL_UUID "7e4d6565-7446-6f62-a001-000000000008"
#define MEET_FOB_POMO_UUID "7e4d6565-7446-6f62-a001-000000000009"
#define MEET_FOB_CALL_INFO_UUID "7e4d6565-7446-6f62-a001-00000000000a"

#define MEET_FOB_CMD_MUTE_TAP 0x01u
#define MEET_FOB_CMD_CAMERA_TAP 0x02u
#define MEET_FOB_CMD_MEET_YES 0x03u
#define MEET_FOB_CMD_MEET_NO 0x04u
#define MEET_FOB_CMD_CAL_DISMISS 0x05u
#define MEET_FOB_CMD_POMO_TOGGLE 0x06u
#define MEET_FOB_CMD_POMO_STOP 0x07u
#define MEET_FOB_CMD_HAND_TAP 0x08u
#define MEET_FOB_CMD_REACT_BASE 0x10u
#define MEET_FOB_REACT_COUNT 9u
#define MEET_FOB_CMD_CHAR_BASE 0x20u

#define MEET_FOB_STATUS_WAIT 0x00u
#define MEET_FOB_STATUS_LIVE 0x01u
#define MEET_FOB_STATUS_MUTED 0x02u
#define MEET_FOB_STATUS_PAIRING 0x03u

#define MEET_FOB_CAM_UNKNOWN 0x00u
#define MEET_FOB_CAM_ON 0x01u
#define MEET_FOB_CAM_OFF 0x02u

#define MEET_FOB_STATUS_LEN 4u
#define MEET_FOB_STATUS_LEN_LEGACY 2u

#define MEET_FOB_MODE_FACE 0x00u
#define MEET_FOB_MODE_PROMPT 0x01u
#define MEET_FOB_MODE_MEET 0x02u
#define MEET_FOB_MODE_CALENDAR 0x03u

#define MEET_FOB_CHAR_LUMA 0x00u
#define MEET_FOB_CHAR_MOCHI 0x01u
#define MEET_FOB_CHAR_BIT 0x02u

#define MEET_FOB_USB_VID 0x303Au
#define MEET_FOB_USB_PID 0x80F0u

#define MEET_FOB_HID_REPORT_MUTE 0x01u
#define MEET_FOB_HID_REPORT_LED 0x02u

#define MEET_FOB_PROTO_VER 1u
#define MEET_FOB_INFO_LEN 8u
#define MEET_FOB_CONFIG_LEN 8u
#define MEET_FOB_BATT_UNKNOWN 255u

#define MEET_FOB_INFO_FLAG_CHARGING 0x01u
#define MEET_FOB_INFO_FLAG_USB 0x02u
#define MEET_FOB_INFO_FLAG_SLEEP_EN 0x04u
#define MEET_FOB_INFO_FLAG_OTA 0x08u

#define MEET_FOB_SLEEP_ACTIVE 0u
#define MEET_FOB_SLEEP_DIM 1u
#define MEET_FOB_SLEEP_OFF 2u

#define MEET_FOB_TIMEOUT_MIN_S 5u
#define MEET_FOB_TIMEOUT_MAX_S 3600u
#define MEET_FOB_DIM_DEFAULT_S 15u
#define MEET_FOB_OFF_DEFAULT_S 30u
#define MEET_FOB_DEEP_DEFAULT_S 120u

#define MEET_FOB_FW_MAJOR 1u
#define MEET_FOB_FW_MINOR 5u
#define MEET_FOB_FW_PATCH 0u

#define MEET_FOB_CAL_LEN 32u
#define MEET_FOB_CAL_TITLE_LEN 30u
#define MEET_FOB_CAL_MINUTES_UNKNOWN (-1)

#define MEET_FOB_CALL_INFO_LEN 68u
#define MEET_FOB_CALL_SPEAKER_LEN 32u
#define MEET_FOB_CALL_TITLE_LEN 32u
#define MEET_FOB_CALL_FLAG_HAND_SELF 0x01u
#define MEET_FOB_CALL_FLAG_PRESENTING 0x02u

#define MEET_FOB_POMO_LEN 8u
#define MEET_FOB_POMO_FLAG_RUNNING 0x01u
#define MEET_FOB_POMO_FLAG_PAUSED 0x02u
#define MEET_FOB_POMO_FLAG_ALERT 0x04u
#define MEET_FOB_POMO_IDLE 0u
#define MEET_FOB_POMO_FOCUS 1u
#define MEET_FOB_POMO_BREAK 2u
#define MEET_FOB_POMO_LONG 3u
#define MEET_FOB_POMO_FOCUS_S 1500u
#define MEET_FOB_POMO_BREAK_S 300u
#define MEET_FOB_POMO_LONG_S 900u
#define MEET_FOB_POMO_ROUNDS 4u

#define MEET_FOB_OTA_OP_HELLO 0x00u
#define MEET_FOB_OTA_OP_START 0x01u
#define MEET_FOB_OTA_OP_COMMIT 0x02u
#define MEET_FOB_OTA_OP_ABORT 0x03u
#define MEET_FOB_OTA_OP_DATA 0x04u
#define MEET_FOB_OTA_OP_STATUS 0x10u

#define MEET_FOB_OTA_STATE_IDLE 0u
#define MEET_FOB_OTA_STATE_READY 1u
#define MEET_FOB_OTA_STATE_WRITING 2u
#define MEET_FOB_OTA_STATE_VERIFY 3u
#define MEET_FOB_OTA_STATE_REBOOT 4u
#define MEET_FOB_OTA_STATE_ERROR 5u

#define MEET_FOB_OTA_ERR_NONE 0u
#define MEET_FOB_OTA_ERR_BUSY 1u
#define MEET_FOB_OTA_ERR_SIZE 2u
#define MEET_FOB_OTA_ERR_OFFSET 3u
#define MEET_FOB_OTA_ERR_WRITE 4u
#define MEET_FOB_OTA_ERR_HASH 5u
#define MEET_FOB_OTA_ERR_COMMIT 6u
#define MEET_FOB_OTA_ERR_STATE 7u
#define MEET_FOB_OTA_ERR_PROTO 8u

#define MEET_FOB_OTA_SHA_LEN 32u
#define MEET_FOB_OTA_START_LEN 37u
#define MEET_FOB_OTA_STATUS_LEN 12u
#define MEET_FOB_OTA_DATA_HDR 4u
#define MEET_FOB_OTA_DATA_MAX 1024u
#define MEET_FOB_OTA_MIN_IMAGE 4096u
#define MEET_FOB_OTA_MAX_IMAGE (4u * 1024u * 1024u)

#define MEET_FOB_CDC_MAGIC0 0xA5u
#define MEET_FOB_CDC_MAGIC1 0x5Au
#define MEET_FOB_CDC_HDR_LEN 5u
#define MEET_FOB_CDC_CRC_LEN 2u

/** Device telemetry reported on the Info characteristic. */
typedef struct {
  uint8_t battery;
  uint8_t flags;
  uint8_t stage;
  uint8_t fw_major;
  uint8_t fw_minor;
  uint8_t fw_patch;
} meet_fob_info_t;

/** OTA progress snapshot shared by BLE notify and USB CDC. */
typedef struct {
  uint8_t state;
  uint8_t err;
  uint8_t percent;
  uint32_t received;
  uint32_t size;
} meet_fob_ota_status_t;

/** Sleep enable flag and idle timeouts in seconds. */
typedef struct {
  uint8_t enabled;
  uint16_t dim_s;
  uint16_t off_s;
  uint16_t deep_s;
} meet_fob_sleep_config_t;

/** Helper-to-fob status write: call state, camera, UI mode, character. */
typedef struct {
  uint8_t status;
  uint8_t camera;
  uint8_t mode;
  uint8_t character;
} meet_fob_status_pkt_t;

/** Helper-to-fob Calendar alert: minutes until start and event title. */
typedef struct {
  int16_t minutes;
  char title[MEET_FOB_CAL_TITLE_LEN];
} meet_fob_calendar_t;

/** Helper-to-fob live Google Meet telemetry: active speaker, title, participants, hand/presenting flags. */
typedef struct {
  uint8_t flags;
  uint8_t participants;
  uint8_t hands_count;
  char speaker[MEET_FOB_CALL_SPEAKER_LEN];
  char title[MEET_FOB_CALL_TITLE_LEN];
} meet_fob_call_info_t;

/** Helper-to-fob Pomodoro snapshot: flags, phase, remaining time. */
typedef struct {
  uint8_t flags;
  uint8_t phase;
  uint8_t round;
  uint16_t remaining_s;
  uint16_t duration_s;
} meet_fob_pomo_t;

/** True when @p status is a known helper/UI status byte. */
static inline bool meet_fob_status_valid(uint8_t status) {
  return status <= MEET_FOB_STATUS_PAIRING;
}

/** True when @p camera is a known camera-state byte. */
static inline bool meet_fob_camera_valid(uint8_t camera) {
  return camera <= MEET_FOB_CAM_OFF;
}

/** True when @p mode is Face, Prompt, Meet, or Calendar. */
static inline bool meet_fob_mode_valid(uint8_t mode) {
  return mode <= MEET_FOB_MODE_CALENDAR;
}

/** True when @p character is Luma, Mochi, or Bit. */
static inline bool meet_fob_character_valid(uint8_t character) {
  return character <= MEET_FOB_CHAR_BIT;
}

/** True when the helper reports LIVE or MUTED. */
static inline bool meet_fob_status_in_call(uint8_t status) {
  return status == MEET_FOB_STATUS_LIVE || status == MEET_FOB_STATUS_MUTED;
}

/** True when @p cmd is a helper action the fob can notify. */
static inline bool meet_fob_cmd_valid(uint8_t cmd) {
  if (cmd == MEET_FOB_CMD_MUTE_TAP || cmd == MEET_FOB_CMD_CAMERA_TAP ||
      cmd == MEET_FOB_CMD_MEET_YES || cmd == MEET_FOB_CMD_MEET_NO ||
      cmd == MEET_FOB_CMD_CAL_DISMISS || cmd == MEET_FOB_CMD_POMO_TOGGLE ||
      cmd == MEET_FOB_CMD_POMO_STOP || cmd == MEET_FOB_CMD_HAND_TAP) {
    return true;
  }
  if (cmd >= MEET_FOB_CMD_REACT_BASE &&
      cmd < (uint8_t)(MEET_FOB_CMD_REACT_BASE + MEET_FOB_REACT_COUNT)) {
    return true;
  }
  return cmd >= MEET_FOB_CMD_CHAR_BASE &&
         cmd < (uint8_t)(MEET_FOB_CMD_CHAR_BASE + 3u);
}

/**
 * Unpack a status write. One- or two-byte payloads stay valid and map to
 * Face mode with Luma. Four-byte payloads carry mode and character.
 */
static inline bool meet_fob_status_unpack(const uint8_t *in, uint16_t len,
                                          meet_fob_status_pkt_t *out) {
  if (in == NULL || out == NULL || len < 1 || !meet_fob_status_valid(in[0])) {
    return false;
  }
  out->status = in[0];
  out->camera = (len >= 2 && meet_fob_camera_valid(in[1]))
                    ? in[1]
                    : MEET_FOB_CAM_UNKNOWN;
  if (len >= MEET_FOB_STATUS_LEN) {
    if (!meet_fob_mode_valid(in[2]) || !meet_fob_character_valid(in[3])) {
      return false;
    }
    out->mode = in[2];
    out->character = in[3];
    return true;
  }
  out->mode = MEET_FOB_MODE_FACE;
  out->character = MEET_FOB_CHAR_LUMA;
  return true;
}

/** Pack a 4-byte status payload. */
static inline void meet_fob_status_pack(const meet_fob_status_pkt_t *pkt,
                                        uint8_t out[MEET_FOB_STATUS_LEN]) {
  memset(out, 0, MEET_FOB_STATUS_LEN);
  if (pkt == NULL) {
    return;
  }
  out[0] = pkt->status;
  out[1] = pkt->camera;
  out[2] = pkt->mode;
  out[3] = pkt->character;
}

/** Pack a Calendar alert. Title is truncated and always NUL-terminated. */
static inline void meet_fob_calendar_pack(const meet_fob_calendar_t *cal,
                                          uint8_t out[MEET_FOB_CAL_LEN]) {
  memset(out, 0, MEET_FOB_CAL_LEN);
  if (cal == NULL) {
    return;
  }
  out[0] = (uint8_t)((uint16_t)cal->minutes & 0xffu);
  out[1] = (uint8_t)(((uint16_t)cal->minutes >> 8) & 0xffu);
  memcpy(out + 2, cal->title, MEET_FOB_CAL_TITLE_LEN - 1u);
  out[MEET_FOB_CAL_LEN - 1u] = 0;
}

/** Unpack a 32-byte Calendar alert. Title is forced to a C string. */
static inline bool meet_fob_calendar_unpack(const uint8_t *in, uint16_t len,
                                            meet_fob_calendar_t *out) {
  if (in == NULL || out == NULL || len < MEET_FOB_CAL_LEN) {
    return false;
  }
  memset(out, 0, sizeof(*out));
  out->minutes = (int16_t)((uint16_t)in[0] | ((uint16_t)in[1] << 8));
  memcpy(out->title, in + 2, MEET_FOB_CAL_TITLE_LEN - 1u);
  out->title[MEET_FOB_CAL_TITLE_LEN - 1u] = '\0';
  return true;
}

/** Pack live Meet call info into a 68-byte GATT payload. */
static inline void meet_fob_call_info_pack(const meet_fob_call_info_t *ci,
                                           uint8_t out[MEET_FOB_CALL_INFO_LEN]) {
  memset(out, 0, MEET_FOB_CALL_INFO_LEN);
  if (ci == NULL) {
    return;
  }
  out[0] = MEET_FOB_PROTO_VER;
  out[1] = ci->flags;
  out[2] = ci->participants;
  out[3] = ci->hands_count;
  memcpy(out + 4, ci->speaker, MEET_FOB_CALL_SPEAKER_LEN - 1u);
  out[4u + MEET_FOB_CALL_SPEAKER_LEN - 1u] = 0;
  memcpy(out + 36, ci->title, MEET_FOB_CALL_TITLE_LEN - 1u);
  out[36u + MEET_FOB_CALL_TITLE_LEN - 1u] = 0;
}

/** Unpack extended STATUS_UUID payload (4-byte status + compact call_info). */
static inline bool meet_fob_status_ext_unpack(const uint8_t *in, uint16_t len,
                                              meet_fob_status_pkt_t *st,
                                              meet_fob_call_info_t *ci,
                                              bool *has_ci) {
  if (has_ci) *has_ci = false;
  if (!meet_fob_status_unpack(in, len, st)) {
    return false;
  }
  if (ci == NULL || len < 10u || in[4] != MEET_FOB_PROTO_VER) {
    return true;
  }
  uint8_t spk_len = in[8];
  if (spk_len >= MEET_FOB_CALL_SPEAKER_LEN) spk_len = MEET_FOB_CALL_SPEAKER_LEN - 1u;
  if ((uint16_t)(9u + spk_len + 1u) > len) {
    return true;
  }
  uint8_t ttl_len = in[9u + spk_len];
  if (ttl_len >= MEET_FOB_CALL_TITLE_LEN) ttl_len = MEET_FOB_CALL_TITLE_LEN - 1u;
  if ((uint16_t)(10u + spk_len + ttl_len) > len) {
    return true;
  }
  memset(ci, 0, sizeof(*ci));
  ci->flags = in[5];
  ci->participants = in[6];
  ci->hands_count = in[7];
  if (spk_len > 0u) memcpy(ci->speaker, in + 9u, spk_len);
  ci->speaker[spk_len] = '\0';
  if (ttl_len > 0u) memcpy(ci->title, in + 10u + spk_len, ttl_len);
  ci->title[ttl_len] = '\0';
  if (has_ci) *has_ci = true;
  return true;
}

/** Unpack a 68-byte live Meet call info payload. Strings are forced NUL-terminated. */
static inline bool meet_fob_call_info_unpack(const uint8_t *in, uint16_t len,
                                             meet_fob_call_info_t *out) {
  if (in == NULL || out == NULL || len < MEET_FOB_CALL_INFO_LEN) {
    return false;
  }
  if (in[0] != MEET_FOB_PROTO_VER) {
    return false;
  }
  memset(out, 0, sizeof(*out));
  out->flags = in[1];
  out->participants = in[2];
  out->hands_count = in[3];
  memcpy(out->speaker, in + 4, MEET_FOB_CALL_SPEAKER_LEN - 1u);
  out->speaker[MEET_FOB_CALL_SPEAKER_LEN - 1u] = '\0';
  memcpy(out->title, in + 36, MEET_FOB_CALL_TITLE_LEN - 1u);
  out->title[MEET_FOB_CALL_TITLE_LEN - 1u] = '\0';
  return true;
}

/** True when @p phase is idle, focus, break, or long break. */
static inline bool meet_fob_pomo_phase_valid(uint8_t phase) {
  return phase <= MEET_FOB_POMO_LONG;
}

/** Fill an idle Pomodoro snapshot at the default focus length. */
static inline void meet_fob_pomo_idle(meet_fob_pomo_t *pomo) {
  if (pomo == NULL) {
    return;
  }
  pomo->flags = 0;
  pomo->phase = MEET_FOB_POMO_IDLE;
  pomo->round = 0;
  pomo->remaining_s = MEET_FOB_POMO_FOCUS_S;
  pomo->duration_s = MEET_FOB_POMO_FOCUS_S;
}

/** Pack an 8-byte Pomodoro payload. */
static inline void meet_fob_pomo_pack(const meet_fob_pomo_t *pomo,
                                      uint8_t out[MEET_FOB_POMO_LEN]) {
  memset(out, 0, MEET_FOB_POMO_LEN);
  if (pomo == NULL) {
    return;
  }
  out[0] = MEET_FOB_PROTO_VER;
  out[1] = pomo->flags;
  out[2] = pomo->phase;
  out[3] = pomo->round;
  out[4] = (uint8_t)(pomo->remaining_s & 0xffu);
  out[5] = (uint8_t)((pomo->remaining_s >> 8) & 0xffu);
  out[6] = (uint8_t)(pomo->duration_s & 0xffu);
  out[7] = (uint8_t)((pomo->duration_s >> 8) & 0xffu);
}

/** Unpack an 8-byte Pomodoro payload. */
static inline bool meet_fob_pomo_unpack(const uint8_t *in, uint16_t len,
                                        meet_fob_pomo_t *pomo) {
  if (in == NULL || pomo == NULL || len < MEET_FOB_POMO_LEN) {
    return false;
  }
  if (in[0] != MEET_FOB_PROTO_VER) {
    return false;
  }
  pomo->flags = in[1];
  pomo->phase = in[2];
  pomo->round = in[3];
  pomo->remaining_s = (uint16_t)in[4] | ((uint16_t)in[5] << 8);
  pomo->duration_s = (uint16_t)in[6] | ((uint16_t)in[7] << 8);
  if (!meet_fob_pomo_phase_valid(pomo->phase) ||
      pomo->round > MEET_FOB_POMO_ROUNDS) {
    return false;
  }
  if ((pomo->flags & ~(MEET_FOB_POMO_FLAG_RUNNING | MEET_FOB_POMO_FLAG_PAUSED |
                       MEET_FOB_POMO_FLAG_ALERT)) != 0) {
    return false;
  }
  return pomo->duration_s > 0u && pomo->remaining_s <= pomo->duration_s;
}

/** True when the snapshot should keep a timer ring on the face. */
static inline bool meet_fob_pomo_active(const meet_fob_pomo_t *pomo) {
  if (pomo == NULL) {
    return false;
  }
  return pomo->phase != MEET_FOB_POMO_IDLE ||
         (pomo->flags & (MEET_FOB_POMO_FLAG_RUNNING | MEET_FOB_POMO_FLAG_PAUSED |
                         MEET_FOB_POMO_FLAG_ALERT)) != 0;
}

/** Encode a one-byte mute-tap command. */
static inline uint8_t meet_fob_cmd_mute_tap(void) { return MEET_FOB_CMD_MUTE_TAP; }

/** Encode a Meet reaction command for index 0..8. */
static inline uint8_t meet_fob_cmd_react(uint8_t index) {
  return (uint8_t)(MEET_FOB_CMD_REACT_BASE + index);
}

/** Encode a Faces-cycle command for Luma, Mochi, or Bit. */
static inline uint8_t meet_fob_cmd_character(uint8_t character) {
  if (!meet_fob_character_valid(character)) {
    character = MEET_FOB_CHAR_LUMA;
  }
  return (uint8_t)(MEET_FOB_CMD_CHAR_BASE + character);
}

/** Character id from a Faces-cycle command. */
static inline uint8_t meet_fob_cmd_character_id(uint8_t cmd) {
  const uint8_t character = (uint8_t)(cmd - MEET_FOB_CMD_CHAR_BASE);
  return meet_fob_character_valid(character) ? character : MEET_FOB_CHAR_LUMA;
}

/** True when @p cmd reports a fob character change. */
static inline bool meet_fob_cmd_is_character(uint8_t cmd) {
  return cmd >= MEET_FOB_CMD_CHAR_BASE &&
         cmd < (uint8_t)(MEET_FOB_CMD_CHAR_BASE + 3u);
}

/** Fill default sleep settings: enabled, 15 s / 30 s / 120 s. */
static inline void meet_fob_sleep_config_default(meet_fob_sleep_config_t *cfg) {
  if (cfg == NULL) {
    return;
  }
  cfg->enabled = 1u;
  cfg->dim_s = MEET_FOB_DIM_DEFAULT_S;
  cfg->off_s = MEET_FOB_OFF_DEFAULT_S;
  cfg->deep_s = MEET_FOB_DEEP_DEFAULT_S;
}

/** True when timeouts are in range and strictly increasing. */
static inline bool meet_fob_sleep_config_valid(const meet_fob_sleep_config_t *cfg) {
  if (cfg == NULL) {
    return false;
  }
  if (cfg->enabled > 1u) {
    return false;
  }
  if (cfg->dim_s < MEET_FOB_TIMEOUT_MIN_S || cfg->dim_s > MEET_FOB_TIMEOUT_MAX_S) {
    return false;
  }
  if (cfg->off_s < MEET_FOB_TIMEOUT_MIN_S || cfg->off_s > MEET_FOB_TIMEOUT_MAX_S) {
    return false;
  }
  if (cfg->deep_s < MEET_FOB_TIMEOUT_MIN_S ||
      cfg->deep_s > MEET_FOB_TIMEOUT_MAX_S) {
    return false;
  }
  return cfg->dim_s < cfg->off_s && cfg->off_s < cfg->deep_s;
}

/** Pack Info into an 8-byte GATT payload. */
static inline void meet_fob_info_pack(const meet_fob_info_t *info,
                                      uint8_t out[MEET_FOB_INFO_LEN]) {
  memset(out, 0, MEET_FOB_INFO_LEN);
  if (info == NULL) {
    return;
  }
  out[0] = MEET_FOB_PROTO_VER;
  out[1] = info->battery;
  out[2] = info->flags;
  out[3] = info->stage;
  out[4] = info->fw_major;
  out[5] = info->fw_minor;
  out[6] = info->fw_patch;
}

/** Unpack an 8-byte Info payload. Returns false on bad length or version. */
static inline bool meet_fob_info_unpack(const uint8_t *in, uint16_t len,
                                        meet_fob_info_t *info) {
  if (in == NULL || info == NULL || len < MEET_FOB_INFO_LEN) {
    return false;
  }
  if (in[0] != MEET_FOB_PROTO_VER) {
    return false;
  }
  info->battery = in[1];
  info->flags = in[2];
  info->stage = in[3];
  info->fw_major = in[4];
  info->fw_minor = in[5];
  info->fw_patch = in[6];
  return info->stage <= MEET_FOB_SLEEP_OFF;
}

/** Pack sleep config into an 8-byte GATT payload. */
static inline void meet_fob_config_pack(const meet_fob_sleep_config_t *cfg,
                                        uint8_t out[MEET_FOB_CONFIG_LEN]) {
  memset(out, 0, MEET_FOB_CONFIG_LEN);
  if (cfg == NULL) {
    return;
  }
  out[0] = MEET_FOB_PROTO_VER;
  out[1] = cfg->enabled;
  out[2] = (uint8_t)(cfg->dim_s & 0xffu);
  out[3] = (uint8_t)((cfg->dim_s >> 8) & 0xffu);
  out[4] = (uint8_t)(cfg->off_s & 0xffu);
  out[5] = (uint8_t)((cfg->off_s >> 8) & 0xffu);
  out[6] = (uint8_t)(cfg->deep_s & 0xffu);
  out[7] = (uint8_t)((cfg->deep_s >> 8) & 0xffu);
}

/** CRC-16/CCITT-FALSE over @p data. */
static inline uint16_t meet_fob_crc16(const uint8_t *data, uint16_t len) {
  uint16_t crc = 0xffffu;
  if (data == NULL) {
    return crc;
  }
  for (uint16_t i = 0; i < len; i++) {
    crc ^= (uint16_t)data[i] << 8;
    for (uint8_t bit = 0; bit < 8; bit++) {
      if ((crc & 0x8000u) != 0) {
        crc = (uint16_t)((crc << 1) ^ 0x1021u);
      } else {
        crc = (uint16_t)(crc << 1);
      }
    }
  }
  return crc;
}

/** True when @p size fits an OTA app slot. */
static inline bool meet_fob_ota_size_valid(uint32_t size) {
  return size >= MEET_FOB_OTA_MIN_IMAGE && size <= MEET_FOB_OTA_MAX_IMAGE;
}

/** Pack a 12-byte OTA status payload. */
static inline void meet_fob_ota_status_pack(const meet_fob_ota_status_t *st,
                                            uint8_t out[MEET_FOB_OTA_STATUS_LEN]) {
  memset(out, 0, MEET_FOB_OTA_STATUS_LEN);
  if (st == NULL) {
    return;
  }
  out[0] = MEET_FOB_PROTO_VER;
  out[1] = st->state;
  out[2] = st->err;
  out[3] = st->percent;
  out[4] = (uint8_t)(st->received & 0xffu);
  out[5] = (uint8_t)((st->received >> 8) & 0xffu);
  out[6] = (uint8_t)((st->received >> 16) & 0xffu);
  out[7] = (uint8_t)((st->received >> 24) & 0xffu);
  out[8] = (uint8_t)(st->size & 0xffu);
  out[9] = (uint8_t)((st->size >> 8) & 0xffu);
  out[10] = (uint8_t)((st->size >> 16) & 0xffu);
  out[11] = (uint8_t)((st->size >> 24) & 0xffu);
}

/** Unpack a 12-byte OTA status payload. */
static inline bool meet_fob_ota_status_unpack(const uint8_t *in, uint16_t len,
                                              meet_fob_ota_status_t *st) {
  if (in == NULL || st == NULL || len < MEET_FOB_OTA_STATUS_LEN) {
    return false;
  }
  if (in[0] != MEET_FOB_PROTO_VER) {
    return false;
  }
  st->state = in[1];
  st->err = in[2];
  st->percent = in[3];
  st->received = (uint32_t)in[4] | ((uint32_t)in[5] << 8) |
                 ((uint32_t)in[6] << 16) | ((uint32_t)in[7] << 24);
  st->size = (uint32_t)in[8] | ((uint32_t)in[9] << 8) |
             ((uint32_t)in[10] << 16) | ((uint32_t)in[11] << 24);
  return st->state <= MEET_FOB_OTA_STATE_ERROR;
}

/** Unpack a BLE START control write: opcode, size, SHA-256. */
static inline bool meet_fob_ota_start_unpack(const uint8_t *in, uint16_t len,
                                             uint32_t *size,
                                             uint8_t sha[MEET_FOB_OTA_SHA_LEN]) {
  if (in == NULL || size == NULL || sha == NULL ||
      len < MEET_FOB_OTA_START_LEN) {
    return false;
  }
  if (in[0] != MEET_FOB_OTA_OP_START) {
    return false;
  }
  *size = (uint32_t)in[1] | ((uint32_t)in[2] << 8) | ((uint32_t)in[3] << 16) |
          ((uint32_t)in[4] << 24);
  memcpy(sha, in + 5, MEET_FOB_OTA_SHA_LEN);
  return meet_fob_ota_size_valid(*size);
}

/** Unpack and validate an 8-byte Config payload. */
static inline bool meet_fob_config_unpack(const uint8_t *in, uint16_t len,
                                          meet_fob_sleep_config_t *cfg) {
  if (in == NULL || cfg == NULL || len < MEET_FOB_CONFIG_LEN) {
    return false;
  }
  if (in[0] != MEET_FOB_PROTO_VER) {
    return false;
  }
  cfg->enabled = in[1];
  cfg->dim_s = (uint16_t)in[2] | ((uint16_t)in[3] << 8);
  cfg->off_s = (uint16_t)in[4] | ((uint16_t)in[5] << 8);
  cfg->deep_s = (uint16_t)in[6] | ((uint16_t)in[7] << 8);
  return meet_fob_sleep_config_valid(cfg);
}

#ifdef __cplusplus
}
#endif

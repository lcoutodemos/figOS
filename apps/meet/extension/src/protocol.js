/** Shared Meet fob GATT constants. Keep in sync with protocol/meet_fob_protocol.h */
export const DEVICE_NAME = "Meet Fob";
export const SVC_UUID = "7e4d6565-7446-6f62-a001-000000000001";
export const CMD_UUID = "7e4d6565-7446-6f62-a001-000000000002";
export const STATUS_UUID = "7e4d6565-7446-6f62-a001-000000000003";
export const INFO_UUID = "7e4d6565-7446-6f62-a001-000000000004";
export const CONFIG_UUID = "7e4d6565-7446-6f62-a001-000000000005";
export const OTA_CTRL_UUID = "7e4d6565-7446-6f62-a001-000000000006";
export const OTA_DATA_UUID = "7e4d6565-7446-6f62-a001-000000000007";
export const CAL_UUID = "7e4d6565-7446-6f62-a001-000000000008";
export const POMO_UUID = "7e4d6565-7446-6f62-a001-000000000009";
export const CALL_INFO_UUID = "7e4d6565-7446-6f62-a001-00000000000a";

export const CMD_MUTE_TAP = 0x01;
export const CMD_CAMERA_TAP = 0x02;
export const CMD_MEET_YES = 0x03;
export const CMD_MEET_NO = 0x04;
export const CMD_CAL_DISMISS = 0x05;
export const CMD_POMO_TOGGLE = 0x06;
export const CMD_POMO_STOP = 0x07;
export const CMD_HAND_TAP = 0x08;
export const CMD_REACT_BASE = 0x10;
export const REACT_COUNT = 9;
export const CMD_CHAR_BASE = 0x20;

export const STATUS_WAIT = 0x00;
export const STATUS_LIVE = 0x01;
export const STATUS_MUTED = 0x02;
export const STATUS_PAIRING = 0x03;

export const CAM_UNKNOWN = 0x00;
export const CAM_ON = 0x01;
export const CAM_OFF = 0x02;

export const STATUS_LEN = 4;
export const MODE_FACE = 0x00;
export const MODE_PROMPT = 0x01;
export const MODE_MEET = 0x02;
export const MODE_CALENDAR = 0x03;

export const CAL_LEN = 32;
export const CAL_TITLE_LEN = 30;
export const CAL_MINUTES_UNKNOWN = -1;

export const CALL_INFO_LEN = 68;
export const CALL_SPEAKER_LEN = 32;
export const CALL_TITLE_LEN = 32;
export const CALL_FLAG_HAND_SELF = 0x01;
export const CALL_FLAG_PRESENTING = 0x02;

export const POMO_LEN = 8;
export const POMO_FLAG_RUNNING = 0x01;
export const POMO_FLAG_PAUSED = 0x02;
export const POMO_FLAG_ALERT = 0x04;

export const CHAR_LUMA = 0x00;
export const CHAR_MOCHI = 0x01;
export const CHAR_BIT = 0x02;

export const CHARACTERS = [
  { id: CHAR_LUMA, key: "luma", name: "Luma" },
  { id: CHAR_MOCHI, key: "mochi", name: "Mochi" },
  { id: CHAR_BIT, key: "bit", name: "Bit" },
];

export const PROTO_VER = 1;
export const INFO_LEN = 8;
export const CONFIG_LEN = 8;
export const BATT_UNKNOWN = 255;

export const INFO_FLAG_CHARGING = 0x01;
export const INFO_FLAG_USB = 0x02;
export const INFO_FLAG_SLEEP_EN = 0x04;
export const INFO_FLAG_OTA = 0x08;

export const OTA_OP_HELLO = 0x00;
export const OTA_OP_START = 0x01;
export const OTA_OP_COMMIT = 0x02;
export const OTA_OP_ABORT = 0x03;
export const OTA_OP_DATA = 0x04;
export const OTA_OP_STATUS = 0x10;

export const OTA_STATE_IDLE = 0;
export const OTA_STATE_READY = 1;
export const OTA_STATE_WRITING = 2;
export const OTA_STATE_VERIFY = 3;
export const OTA_STATE_REBOOT = 4;
export const OTA_STATE_ERROR = 5;

export const OTA_SHA_LEN = 32;
export const OTA_STATUS_LEN = 12;
export const OTA_DATA_HDR = 4;
export const CDC_MAGIC0 = 0xa5;
export const CDC_MAGIC1 = 0x5a;
export const CDC_HDR_LEN = 5;

export const USB_VID = 0x303a;
export const USB_PID_APP = 0x80f0;
export const USB_PID_JTAG = 0x1001;

export const SLEEP_ACTIVE = 0;
export const SLEEP_DIM = 1;
export const SLEEP_OFF = 2;

export const TIMEOUT_MIN_S = 5;
export const TIMEOUT_MAX_S = 3600;

/** Meet standard reaction row, left to right. */
export const REACTIONS = ["💖", "👍", "🎉", "👏", "😂", "😮", "😢", "🤔", "👎"];

export function isReactionCmd(cmd) {
  return cmd >= CMD_REACT_BASE && cmd < CMD_REACT_BASE + REACT_COUNT;
}

export function reactionIndex(cmd) {
  return cmd - CMD_REACT_BASE;
}

/** True when the fob reports a Faces-cycle character change. */
export function isCharacterCmd(cmd) {
  return cmd >= CMD_CHAR_BASE && cmd < CMD_CHAR_BASE + 3;
}

/** Character id from a Faces-cycle command. */
export function characterFromCmd(cmd) {
  return characterId(cmd - CMD_CHAR_BASE);
}

export function cameraByte(cameraOn) {
  if (cameraOn === true) return CAM_ON;
  if (cameraOn === false) return CAM_OFF;
  return CAM_UNKNOWN;
}

export function modeValid(mode) {
  return (
    mode === MODE_FACE ||
    mode === MODE_PROMPT ||
    mode === MODE_MEET ||
    mode === MODE_CALENDAR
  );
}

export function characterValid(character) {
  return (
    character === CHAR_LUMA ||
    character === CHAR_MOCHI ||
    character === CHAR_BIT
  );
}

export function characterId(value) {
  if (typeof value === "number" && characterValid(value)) return value;
  const key = String(value || "").toLowerCase();
  const found = CHARACTERS.find((item) => item.key === key);
  return found ? found.id : CHAR_LUMA;
}

export function characterName(id) {
  const found = CHARACTERS.find((item) => item.id === characterId(id));
  return found ? found.name : "Luma";
}

/** CSS key for Luma, Mochi, or Bit. */
export function characterKey(id) {
  const found = CHARACTERS.find((item) => item.id === characterId(id));
  return found ? found.key : "luma";
}

/** Pack an 8-byte Pomodoro snapshot for the fob. */
export function packPomodoro(state) {
  const bytes = new Uint8Array(POMO_LEN);
  const remaining = Math.max(0, Number(state && state.remainingS) || 0);
  const duration = Math.max(1, Number(state && state.durationS) || 1);
  let flags = 0;
  if (state && state.running) flags |= POMO_FLAG_RUNNING;
  if (state && state.paused) flags |= POMO_FLAG_PAUSED;
  if (state && state.alert) flags |= POMO_FLAG_ALERT;
  bytes[0] = PROTO_VER;
  bytes[1] = flags;
  bytes[2] = state && typeof state.phase === "number" ? state.phase : 0;
  bytes[3] = state && typeof state.round === "number" ? state.round : 0;
  bytes[4] = remaining & 0xff;
  bytes[5] = (remaining >> 8) & 0xff;
  bytes[6] = duration & 0xff;
  bytes[7] = (duration >> 8) & 0xff;
  return bytes;
}

/** Pack a 32-byte Calendar alert: minutes LE, then a UTF-8 title. */
export function packCalendar(alert) {
  const bytes = new Uint8Array(CAL_LEN);
  const minutes =
    alert && Number.isInteger(alert.minutes)
      ? alert.minutes
      : CAL_MINUTES_UNKNOWN;
  const view = new DataView(bytes.buffer);
  view.setInt16(0, minutes, true);
  const title = String((alert && alert.title) || "").slice(
    0,
    CAL_TITLE_LEN - 1,
  );
  bytes.set(new TextEncoder().encode(title), 2);
  return bytes;
}

/** Unpack a Calendar alert written by the helper. */
export function unpackCalendar(view) {
  if (!view || view.byteLength < CAL_LEN) return null;
  const minutes = view.getInt16(0, true);
  const raw = new Uint8Array(view.buffer, view.byteOffset + 2, CAL_TITLE_LEN);
  const title = new TextDecoder().decode(raw).replace(/\0.*$/, "").trim();
  if (!title) return null;
  return { title, minutes };
}

export function packStatus(status, camera, mode, character) {
  return Uint8Array.of(
    typeof status === "number" ? status : STATUS_WAIT,
    typeof camera === "number" ? camera : CAM_UNKNOWN,
    modeValid(mode) ? mode : MODE_FACE,
    characterValid(character) ? character : CHAR_LUMA,
  );
}

export function statusName(status) {
  switch (status) {
    case STATUS_LIVE:
      return "live";
    case STATUS_MUTED:
      return "muted";
    case STATUS_PAIRING:
      return "pairing";
    default:
      return "wait";
  }
}

export function sleepStageName(stage) {
  switch (stage) {
    case SLEEP_DIM:
      return "dim";
    case SLEEP_OFF:
      return "screen off";
    default:
      return "active";
  }
}

export function sleepConfigValid(cfg) {
  if (!cfg) return false;
  const enabled = cfg.enabled ? 1 : 0;
  const dim = Number(cfg.dimS);
  const off = Number(cfg.offS);
  const deep = Number(cfg.deepS);
  if (enabled !== 0 && enabled !== 1) return false;
  if (![dim, off, deep].every((n) => Number.isInteger(n))) return false;
  if (dim < TIMEOUT_MIN_S || dim > TIMEOUT_MAX_S) return false;
  if (off < TIMEOUT_MIN_S || off > TIMEOUT_MAX_S) return false;
  if (deep < TIMEOUT_MIN_S || deep > TIMEOUT_MAX_S) return false;
  return dim < off && off < deep;
}

export function packSleepConfig(cfg) {
  const bytes = new Uint8Array(CONFIG_LEN);
  bytes[0] = PROTO_VER;
  bytes[1] = cfg.enabled ? 1 : 0;
  bytes[2] = cfg.dimS & 0xff;
  bytes[3] = (cfg.dimS >> 8) & 0xff;
  bytes[4] = cfg.offS & 0xff;
  bytes[5] = (cfg.offS >> 8) & 0xff;
  bytes[6] = cfg.deepS & 0xff;
  bytes[7] = (cfg.deepS >> 8) & 0xff;
  return bytes;
}

export function unpackSleepConfig(view) {
  if (!view || view.byteLength < CONFIG_LEN || view.getUint8(0) !== PROTO_VER) {
    return null;
  }
  const cfg = {
    enabled: view.getUint8(1) === 1,
    dimS: view.getUint16(2, true),
    offS: view.getUint16(4, true),
    deepS: view.getUint16(6, true),
  };
  return sleepConfigValid(cfg) ? cfg : null;
}

export function unpackInfo(view) {
  if (!view || view.byteLength < INFO_LEN || view.getUint8(0) !== PROTO_VER) {
    return null;
  }
  const stage = view.getUint8(3);
  if (stage > SLEEP_OFF) return null;
  const flags = view.getUint8(2);
  return {
    battery: view.getUint8(1),
    charging: (flags & INFO_FLAG_CHARGING) !== 0,
    usb: (flags & INFO_FLAG_USB) !== 0,
    sleepEnabled: (flags & INFO_FLAG_SLEEP_EN) !== 0,
    ota: (flags & INFO_FLAG_OTA) !== 0,
    stage,
    firmware: `${view.getUint8(4)}.${view.getUint8(5)}.${view.getUint8(6)}`,
  };
}

/** CRC-16/CCITT-FALSE matching the firmware CDC framer. */
export function crc16(bytes) {
  let crc = 0xffff;
  for (const value of bytes) {
    crc ^= value << 8;
    for (let bit = 0; bit < 8; bit += 1) {
      crc = crc & 0x8000 ? ((crc << 1) ^ 0x1021) & 0xffff : (crc << 1) & 0xffff;
    }
  }
  return crc;
}

export function unpackOtaStatus(view) {
  if (
    !view ||
    view.byteLength < OTA_STATUS_LEN ||
    view.getUint8(0) !== PROTO_VER
  ) {
    return null;
  }
  const state = view.getUint8(1);
  if (state > OTA_STATE_ERROR) return null;
  return {
    state,
    err: view.getUint8(2),
    percent: view.getUint8(3),
    received: view.getUint32(4, true),
    size: view.getUint32(8, true),
  };
}

export function packOtaStart(size, sha256) {
  const bytes = new Uint8Array(5 + OTA_SHA_LEN);
  bytes[0] = OTA_OP_START;
  bytes[1] = size & 0xff;
  bytes[2] = (size >> 8) & 0xff;
  bytes[3] = (size >> 16) & 0xff;
  bytes[4] = (size >> 24) & 0xff;
  bytes.set(sha256, 5);
  return bytes;
}

export function packOtaData(offset, chunk) {
  const bytes = new Uint8Array(OTA_DATA_HDR + chunk.byteLength);
  bytes[0] = offset & 0xff;
  bytes[1] = (offset >> 8) & 0xff;
  bytes[2] = (offset >> 16) & 0xff;
  bytes[3] = (offset >> 24) & 0xff;
  bytes.set(chunk, OTA_DATA_HDR);
  return bytes;
}

export function packCdcFrame(type, payload = new Uint8Array()) {
  const frame = new Uint8Array(CDC_HDR_LEN + payload.byteLength + 2);
  frame[0] = CDC_MAGIC0;
  frame[1] = CDC_MAGIC1;
  frame[2] = type;
  frame[3] = payload.byteLength & 0xff;
  frame[4] = (payload.byteLength >> 8) & 0xff;
  frame.set(payload, CDC_HDR_LEN);
  const crc = crc16(frame.subarray(0, CDC_HDR_LEN + payload.byteLength));
  frame[frame.length - 2] = crc & 0xff;
  frame[frame.length - 1] = (crc >> 8) & 0xff;
  return frame;
}

export function otaErrorText(err) {
  switch (err) {
    case 1:
      return "Fob is already updating";
    case 2:
      return "Firmware image size is invalid";
    case 3:
      return "Firmware chunk offset mismatch";
    case 4:
      return "Fob could not write flash";
    case 5:
      return "Firmware hash mismatch";
    case 6:
      return "Fob rejected the new image";
    case 7:
      return "OTA was not ready for that step";
    case 8:
      return "OTA protocol error";
    default:
      return "OTA failed";
  }
}

/** Pack live Google Meet call info into a 68-byte GATT payload. */
export function packCallInfo(info = {}) {
  const out = new Uint8Array(CALL_INFO_LEN);
  const encoder = new TextEncoder();
  out[0] = PROTO_VER;
  let flags = 0;
  if (info.handRaised) flags |= CALL_FLAG_HAND_SELF;
  if (info.presenting) flags |= CALL_FLAG_PRESENTING;
  out[1] = flags;
  out[2] = Math.max(0, Math.min(255, Number(info.participants) || 0));
  out[3] = Math.max(0, Math.min(255, Number(info.handsCount) || 0));
  const speakerBytes = encoder.encode(String(info.speaker || "").trim());
  out.set(speakerBytes.subarray(0, CALL_SPEAKER_LEN - 1), 4);
  const titleBytes = encoder.encode(String(info.title || "").trim());
  out.set(titleBytes.subarray(0, CALL_TITLE_LEN - 1), 36);
  return out;
}

/** Pack 4-byte status + compact variable-length call info for STATUS_UUID (works even with cached GATT tables). */
export function packStatusWithInfo(status, camera, mode, character, info = {}) {
  const encoder = new TextEncoder();
  const speakerBytes = encoder
    .encode(String(info.speaker || "").trim())
    .subarray(0, CALL_SPEAKER_LEN - 1);
  const titleBytes = encoder
    .encode(String(info.title || "").trim())
    .subarray(0, CALL_TITLE_LEN - 1);
  const out = new Uint8Array(10 + speakerBytes.length + titleBytes.length);
  out[0] = status & 0xff;
  out[1] = camera & 0xff;
  out[2] = mode & 0xff;
  out[3] = character & 0xff;
  out[4] = PROTO_VER;
  let flags = 0;
  if (info.handRaised) flags |= CALL_FLAG_HAND_SELF;
  if (info.presenting) flags |= CALL_FLAG_PRESENTING;
  out[5] = flags;
  out[6] = Math.max(0, Math.min(255, Number(info.participants) || 0));
  out[7] = Math.max(0, Math.min(255, Number(info.handsCount) || 0));
  out[8] = speakerBytes.length;
  out.set(speakerBytes, 9);
  out[9 + speakerBytes.length] = titleBytes.length;
  out.set(titleBytes, 10 + speakerBytes.length);
  return out;
}

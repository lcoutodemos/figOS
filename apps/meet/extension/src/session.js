/**
 * Visible extension page that owns the Web Bluetooth GATT session for figOS Meet.
 */
import {
  CALL_INFO_UUID,
  CAL_UUID,
  CAM_UNKNOWN,
  CHAR_LUMA,
  CMD_CAL_DISMISS,
  CMD_CAMERA_TAP,
  CMD_HAND_TAP,
  CMD_MEET_NO,
  CMD_MEET_YES,
  CMD_MUTE_TAP,
  CMD_UUID,
  DEVICE_NAME,
  MODE_FACE,
  STATUS_UUID,
  STATUS_WAIT,
  SVC_UUID,
  isReactionCmd,
  packCalendar,
  packStatusWithInfo,
  reactionIndex,
  statusName,
} from "./protocol.js";
import { reconnectDelayMs, shouldAutoReconnect } from "./reconnect.js";

const statusEl = document.getElementById("status");
const statusDetailEl = document.getElementById("status-detail");
const connectBtn = document.getElementById("connect");
const meetEl = document.getElementById("meet");
const cameraEl = document.getElementById("camera");
const speakerEl = document.getElementById("speaker");
const titleEl = document.getElementById("meeting-title");
const participantsEl = document.getElementById("participants");
const handEl = document.getElementById("hand");
const presentingEl = document.getElementById("presenting");
const calendarEl = document.getElementById("calendar");
const calendarTitleEl = document.getElementById("calendar-title");
const calendarWhenEl = document.getElementById("calendar-when");
const calendarDismissBtn = document.getElementById("calendar-dismiss");
const calendarNowEl = document.getElementById("calendar-now");
const promptEl = document.getElementById("meet-prompt");
const promptYesBtn = document.getElementById("meet-yes");
const promptNoBtn = document.getElementById("meet-no");
const reopenEl = document.getElementById("meet-reopen");
const reopenBtn = document.getElementById("meet-reopen-btn");

let device = null;
let boundDevice = null;
let cmdChar = null;
let statusChar = null;
let calChar = null;
let callInfoChar = null;

let writing = false;
let pendingStatus = null;
let lastStatus = STATUS_WAIT;
let lastCamera = CAM_UNKNOWN;
let lastMode = MODE_FACE;
let lastCalendarKey = "";
let lastCallInfoKey = "";
let connecting = false;
let reconnectTimer = 0;
let reconnectAttempt = 0;
let connectSeq = 0;

function setStatus(text) {
  const message = String(text || "");
  const lower = message.toLowerCase();
  let state = "idle";
  let label = message;
  if (lower.startsWith("connected")) {
    state = "connected";
    label = "Connected";
  } else if (lower.includes("reconnect")) {
    state = "busy";
    label = "Reconnecting";
  } else if (
    lower.includes("fail") ||
    lower.includes("cancel") ||
    lower.includes("error") ||
    lower.includes("gesture")
  ) {
    state = "error";
    label = lower.includes("cancel") ? "Connect cancelled" : "Connect failed";
  } else if (lower.includes("choose") || lower.includes("connecting")) {
    state = "busy";
    label = "Connecting";
  } else if (lower.includes("disconnect")) {
    state = "error";
    label = "Disconnected";
  }
  statusEl.textContent = label;
  statusEl.title = message;
  statusEl.dataset.state = state;
  if (statusDetailEl) {
    const showDetail = message && message !== label && label !== "Connected";
    statusDetailEl.hidden = !showDetail;
    statusDetailEl.textContent = showDetail ? message : "";
    statusDetailEl.dataset.kind = state === "error" ? "error" : "";
  }
}

function cameraName(cam) {
  if (cam === 1) return "on";
  if (cam === 2) return "off";
  return "unknown";
}

function clearReconnect() {
  if (reconnectTimer) {
    clearTimeout(reconnectTimer);
    reconnectTimer = 0;
  }
}

function scheduleReconnect(reason) {
  if (!shouldAutoReconnect({ device, connecting, flashing: false })) return;
  clearReconnect();
  const delay = reconnectDelayMs(reconnectAttempt++);
  setStatus(`Reconnecting in ${Math.round(delay / 1000)} s (${reason})`);
  reconnectTimer = setTimeout(() => {
    reconnectTimer = 0;
    void connectExistingDevice();
  }, delay);
}

let lastStatusKey = "";

async function flushStatus() {
  if (writing || !statusChar || !pendingStatus) return;
  writing = true;
  try {
    while (pendingStatus && statusChar) {
      const next = pendingStatus;
      pendingStatus = null;
      const bytes = packStatusWithInfo(
        next.status,
        next.camera,
        next.mode,
        CHAR_LUMA,
        next.info,
      );
      if (statusChar.writeValueWithResponse) {
        await statusChar.writeValueWithResponse(bytes);
      } else {
        await statusChar.writeValue(bytes);
      }
    }
  } catch (err) {
    setStatus(`Status write failed: ${err.message || err}`);
  } finally {
    writing = false;
  }
}

function queueStatus(status, camera, mode, info) {
  const key = [
    status,
    camera,
    mode,
    info.speaker,
    info.title,
    info.participants,
    info.handRaised,
    info.presenting,
  ].join("|");
  if (key === lastStatusKey) return;
  lastStatusKey = key;
  lastStatus = status;
  lastCamera = camera;
  lastMode = mode;
  pendingStatus = { status, camera, mode, info };
  void flushStatus();
}

async function writeCalendar(cal) {
  if (!calChar || !cal) return;
  const key = `${cal.minutes}|${cal.title}`;
  if (key === lastCalendarKey) return;
  lastCalendarKey = key;
  try {
    const bytes = packCalendar(cal.title, cal.minutes);
    if (calChar.writeValueWithoutResponse) {
      await calChar.writeValueWithoutResponse(bytes);
    } else {
      await calChar.writeValue(bytes);
    }
  } catch (_err) {
    /* Non-fatal if calendar write drops. */
  }
}

async function writeCallInfo(payload) {
  if (!callInfoChar) return;
  const info = {
    speaker: payload.inCall ? payload.speaker || "" : "",
    title: payload.inCall ? payload.title || "" : "",
    participants: payload.inCall ? payload.participants || 0 : 0,
    handsCount: payload.inCall && payload.handRaised ? 1 : 0,
    handRaised: Boolean(payload.inCall && payload.handRaised),
    presenting: Boolean(payload.inCall && payload.presenting),
  };
  const key = `${info.speaker}|${info.title}|${info.participants}|${info.handRaised}|${info.presenting}`;
  if (key === lastCallInfoKey) return;
  lastCallInfoKey = key;
  try {
    const bytes = packCallInfo(info);
    if (callInfoChar.writeValueWithoutResponse) {
      await callInfoChar.writeValueWithoutResponse(bytes);
    } else {
      await callInfoChar.writeValue(bytes);
    }
  } catch (_err) {
    /* Non-fatal if device runs older firmware without CALL_INFO_UUID. */
  }
}

function applyPayload(payload) {
  if (!payload) return;
  const st = typeof payload.status === "number" ? payload.status : STATUS_WAIT;
  const cam = typeof payload.camera === "number" ? payload.camera : CAM_UNKNOWN;
  const mode = typeof payload.mode === "number" ? payload.mode : MODE_FACE;

  meetEl.textContent = statusName(st);
  cameraEl.textContent = cameraName(cam);
  speakerEl.textContent = payload.inCall && payload.speaker ? payload.speaker : "—";
  titleEl.textContent = payload.inCall && payload.title ? payload.title : "—";
  participantsEl.textContent =
    payload.inCall && payload.participants > 0 ? String(payload.participants) : "—";
  handEl.textContent = payload.inCall && payload.handRaised ? "raised" : "down";
  presentingEl.textContent = payload.inCall && payload.presenting ? "yes" : "no";

  promptEl.hidden = !payload.prompt;
  reopenEl.hidden = !(payload.inCall && payload.decision === "no");

  if (payload.calendar) {
    calendarEl.hidden = false;
    calendarTitleEl.textContent = payload.calendar.title || "Event";
    calendarWhenEl.textContent =
      payload.calendar.minutes > 0
        ? `in ${payload.calendar.minutes} min`
        : "starting now";
    calendarNowEl.textContent = payload.calendar.title || "alert";
    void writeCalendar(payload.calendar);
  } else {
    calendarEl.hidden = true;
    calendarNowEl.textContent = "idle";
    lastCalendarKey = "";
  }

  const info = {
    speaker: payload.inCall ? payload.speaker || "" : "",
    title: payload.inCall ? payload.title || "" : "",
    participants: payload.inCall ? payload.participants || 0 : 0,
    handsCount: payload.inCall && payload.handRaised ? 1 : 0,
    handRaised: Boolean(payload.inCall && payload.handRaised),
    presenting: Boolean(payload.inCall && payload.presenting),
  };
  queueStatus(st, cam, mode, info);
}

async function onCmdNotify(event) {
  const value = event.target.value;
  if (!value || value.byteLength < 1) return;
  const cmd = value.getUint8(0);
  let reply = null;
  if (cmd === CMD_MUTE_TAP) {
    reply = await chrome.runtime.sendMessage({ type: "fob-mute-tap" });
  } else if (cmd === CMD_CAMERA_TAP) {
    reply = await chrome.runtime.sendMessage({ type: "fob-camera-tap" });
  } else if (cmd === CMD_HAND_TAP) {
    reply = await chrome.runtime.sendMessage({ type: "fob-hand-tap" });
  } else if (cmd === CMD_MEET_YES) {
    reply = await chrome.runtime.sendMessage({ type: "fob-meet-yes" });
  } else if (cmd === CMD_MEET_NO) {
    reply = await chrome.runtime.sendMessage({ type: "fob-meet-no" });
  } else if (cmd === CMD_CAL_DISMISS) {
    reply = await chrome.runtime.sendMessage({ type: "fob-cal-dismiss" });
  } else if (isReactionCmd(cmd)) {
    reply = await chrome.runtime.sendMessage({
      type: "fob-react",
      index: reactionIndex(cmd),
    });
  }
  if (reply) applyPayload(reply);
}

function onDisconnected() {
  cmdChar = null;
  statusChar = null;
  calChar = null;
  callInfoChar = null;
  lastCallInfoKey = "";
  lastCalendarKey = "";
  setStatus("Disconnected");
  scheduleReconnect("link dropped");
}

async function attachGatt(target) {
  const seq = ++connectSeq;
  connecting = true;
  clearReconnect();
  try {
    setStatus("Connecting…");
    const server = await target.gatt.connect();
    if (seq !== connectSeq) return;
    const service = await server.getPrimaryService(SVC_UUID);
    cmdChar = await service.getCharacteristic(CMD_UUID);
    statusChar = await service.getCharacteristic(STATUS_UUID);
    try {
      calChar = await service.getCharacteristic(CAL_UUID);
    } catch (_err) {
      calChar = null;
    }
    try {
      callInfoChar = await service.getCharacteristic(CALL_INFO_UUID);
    } catch (_err) {
      callInfoChar = null;
    }
    await cmdChar.startNotifications();
    cmdChar.addEventListener("characteristicvaluechanged", onCmdNotify);

    if (boundDevice !== target) {
      target.addEventListener("gattserverdisconnected", onDisconnected);
      boundDevice = target;
    }
    reconnectAttempt = 0;
    lastStatusKey = "";
    lastCallInfoKey = "";
    lastCalendarKey = "";
    setStatus(`Connected to ${target.name || DEVICE_NAME}`);
    const payload = await chrome.runtime.sendMessage({ type: "helper-query" });
    applyPayload(payload);
  } catch (err) {
    setStatus(`Connect failed: ${err.message || err}`);
    scheduleReconnect("retry");
  } finally {
    connecting = false;
  }
}

async function connectExistingDevice() {
  if (!device || connecting) return;
  await attachGatt(device);
}

async function requestAndConnect() {
  clearReconnect();
  try {
    setStatus("Choose Meet Fob…");
    device = await navigator.bluetooth.requestDevice({
      filters: [{ services: [SVC_UUID] }, { name: DEVICE_NAME }],
      optionalServices: [SVC_UUID],
    });
    await attachGatt(device);
  } catch (err) {
    setStatus(`Connect cancelled: ${err.message || err}`);
  }
}

connectBtn.addEventListener("click", () => {
  void requestAndConnect();
});

promptYesBtn.addEventListener("click", async () => {
  const payload = await chrome.runtime.sendMessage({ type: "meet-prompt-yes" });
  applyPayload(payload);
});

promptNoBtn.addEventListener("click", async () => {
  const payload = await chrome.runtime.sendMessage({ type: "meet-prompt-no" });
  applyPayload(payload);
});

reopenBtn.addEventListener("click", async () => {
  const payload = await chrome.runtime.sendMessage({ type: "meet-prompt-reopen" });
  applyPayload(payload);
});

calendarDismissBtn.addEventListener("click", async () => {
  const payload = await chrome.runtime.sendMessage({ type: "calendar-alert-clear" });
  applyPayload(payload);
});

chrome.runtime.onMessage.addListener((msg) => {
  if (!msg || !msg.type) return;
  if (
    msg.type === "meet-state" ||
    msg.type === "meet-prompt-yes" ||
    msg.type === "meet-prompt-no" ||
    msg.type === "calendar-alert"
  ) {
    void chrome.runtime.sendMessage({ type: "helper-query" }).then(applyPayload);
  }
});

// Poll helper state periodically so active speaker & participants stay live even if a tab reloads.
async function pollHelper() {
  try {
    const payload = await chrome.runtime.sendMessage({ type: "helper-query" });
    applyPayload(payload);
  } catch (_err) {
    /* Extension reloading. */
  }
}

void pollHelper();
setInterval(pollHelper, 1000);

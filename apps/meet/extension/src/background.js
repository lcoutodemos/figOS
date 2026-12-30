/**
 * Routes Google Meet state and figOS BLE commands. GATT lives in session.html.
 */
import { helperMode, parseCalendarAlert } from "./calendar.js";
import {
  STATUS_LIVE,
  STATUS_MUTED,
  STATUS_WAIT,
  cameraByte,
} from "./protocol.js";

const SESSION_PATH = "session.html";

let meetCallActive = false;
let meetDecision = null;
let calendarAlert = null;

async function meetTabs() {
  return chrome.tabs.query({ url: "https://meet.google.com/*" });
}

async function calendarTabs() {
  return chrome.tabs.query({ url: "https://calendar.google.com/*" });
}

async function sendMeet(type, extra) {
  const tabs = await meetTabs();
  for (const tab of tabs) {
    if (tab.id == null) continue;
    try {
      const result = await chrome.tabs.sendMessage(tab.id, { type, ...extra });
      if (result && (result.inCall || result.ok)) return result;
    } catch (_err) {
      /* Tab has no content script yet. */
    }
  }
  return {
    ok: false,
    inCall: false,
    muted: false,
    cameraOn: null,
    handRaised: false,
    presenting: false,
    participants: 0,
    speaker: "",
    title: "",
  };
}

async function queryMeet() {
  return sendMeet("meet-query");
}

function statusFromMeet(state) {
  if (!state || !state.inCall) return STATUS_WAIT;
  if (state.muted === true) return STATUS_MUTED;
  if (state.muted === false) return STATUS_LIVE;
  return null;
}

function currentMode() {
  return helperMode({ meetCallActive, meetDecision, calendarAlert });
}

function payloadFromMeet(state) {
  const cameraKnown =
    state && (state.cameraOn === true || state.cameraOn === false);
  return {
    ...state,
    status: statusFromMeet(state),
    camera: cameraKnown ? cameraByte(state.cameraOn) : null,
    inCall: Boolean(state && state.inCall),
    mode: currentMode(),
    prompt: meetCallActive && meetDecision == null,
    decision: meetDecision,
    calendar: calendarAlert,
    speaker: (state && state.speaker) || "",
    title: (state && state.title) || "",
    participants: Number(state && state.participants) || 0,
    handRaised: Boolean(state && state.handRaised),
    presenting: Boolean(state && state.presenting),
  };
}

async function dismissCalendarAlert() {
  calendarAlert = null;
  const tabs = await calendarTabs();
  for (const tab of tabs) {
    if (tab.id == null) continue;
    try {
      await chrome.tabs.sendMessage(tab.id, { type: "calendar-alert-dismiss" });
    } catch (_err) {
      /* Tab has no content script yet. */
    }
  }
}

async function setMeetPrompt(show) {
  const tabs = await meetTabs();
  for (const tab of tabs) {
    if (tab.id == null) continue;
    try {
      await chrome.tabs.sendMessage(tab.id, {
        type: show ? "meet-prompt-show" : "meet-prompt-hide",
      });
    } catch (_err) {
      /* Tab has no content script yet. */
    }
  }
}

async function noteMeetCall(state) {
  const inCall = Boolean(state && state.inCall);
  if (inCall && !meetCallActive) {
    meetDecision = null;
  }
  if (!inCall) {
    meetDecision = null;
  }
  meetCallActive = inCall;
  await setMeetPrompt(meetCallActive && meetDecision == null);
}

async function answerMeetPrompt(yes) {
  if (!meetCallActive) {
    meetDecision = null;
    await setMeetPrompt(false);
    return payloadFromMeet(await queryMeet());
  }
  meetDecision = yes ? "yes" : "no";
  await setMeetPrompt(false);
  return payloadFromMeet(await queryMeet());
}

async function setBadge(status) {
  const map = {
    [STATUS_LIVE]: { text: "ON", color: "#0F9D58" },
    [STATUS_MUTED]: { text: "OFF", color: "#D7263D" },
    [STATUS_WAIT]: { text: "", color: "#5F6368" },
  };
  const badge = map[status] || map[STATUS_WAIT];
  await chrome.action.setBadgeText({ text: badge.text });
  await chrome.action.setBadgeBackgroundColor({ color: badge.color });
}

chrome.action.onClicked.addListener(async () => {
  const url = chrome.runtime.getURL(SESSION_PATH);
  const existing = await chrome.tabs.query({ url });
  if (existing[0] && existing[0].id != null) {
    await chrome.tabs.update(existing[0].id, { active: true });
    return;
  }
  await chrome.tabs.create({ url });
});

chrome.runtime.onMessage.addListener((msg, _sender, sendResponse) => {
  (async () => {
    if (!msg || !msg.type) return;
    if (msg.type === "meet-state") {
      await noteMeetCall(msg);
      const payload = payloadFromMeet(msg);
      if (typeof payload.status === "number") {
        await setBadge(payload.status);
      }
      sendResponse(payload);
      return;
    }
    if (msg.type === "meet-prompt-yes" || msg.type === "fob-meet-yes") {
      sendResponse(await answerMeetPrompt(true));
      return;
    }
    if (msg.type === "meet-prompt-no" || msg.type === "fob-meet-no") {
      sendResponse(await answerMeetPrompt(false));
      return;
    }
    if (msg.type === "meet-prompt-reopen") {
      if (meetCallActive) {
        meetDecision = null;
        await setMeetPrompt(true);
      }
      sendResponse(payloadFromMeet(await queryMeet()));
      return;
    }
    if (msg.type === "fob-mute-tap") {
      const result = await sendMeet("meet-toggle");
      const payload = payloadFromMeet(result.ok ? result : await queryMeet());
      if (typeof payload.status === "number") {
        await setBadge(payload.status);
      }
      sendResponse(payload);
      return;
    }
    if (msg.type === "fob-camera-tap") {
      const result = await sendMeet("meet-camera");
      const payload = payloadFromMeet(result.ok ? result : await queryMeet());
      if (typeof payload.status === "number") {
        await setBadge(payload.status);
      }
      sendResponse(payload);
      return;
    }
    if (msg.type === "fob-hand-tap") {
      const result = await sendMeet("meet-hand");
      sendResponse(payloadFromMeet(result.ok ? result : await queryMeet()));
      return;
    }
    if (msg.type === "fob-react") {
      const result = await sendMeet("meet-react", { index: msg.index });
      sendResponse(payloadFromMeet(result));
      return;
    }
    if (msg.type === "calendar-alert") {
      const parsed =
        parseCalendarAlert(msg.title, msg.detail) ||
        parseCalendarAlert(msg.detail, msg.title);
      if (parsed) calendarAlert = parsed;
      sendResponse(payloadFromMeet(await queryMeet()));
      return;
    }
    if (msg.type === "calendar-alert-clear" || msg.type === "fob-cal-dismiss") {
      await dismissCalendarAlert();
      sendResponse(payloadFromMeet(await queryMeet()));
      return;
    }
    if (msg.type === "helper-query") {
      const meet = await queryMeet();
      await noteMeetCall(meet);
      const payload = payloadFromMeet(meet);
      if (typeof payload.status === "number") {
        await setBadge(payload.status);
      }
      sendResponse(payload);
    }
  })();
  return true;
});

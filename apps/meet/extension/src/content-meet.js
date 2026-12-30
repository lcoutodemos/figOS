/**
 * Meet tab helper: mute, camera, and standard reactions.
 * Meet has no public control API; selectors can break if the DOM changes.
 */
(() => {
  const POLL_MS = 150;
  const REACTIONS = ["💖", "👍", "🎉", "👏", "😂", "😮", "😢", "🤔", "👎"];
  const REACTION_NAMES = [
    "heart",
    "thumbs up",
    "party",
    "clap",
    "laugh",
    "surprise",
    "sad",
    "thinking",
    "thumbs down",
  ];

  function visible(el) {
    if (!el) return false;
    const style = window.getComputedStyle(el);
    return style.display !== "none" && style.visibility !== "hidden";
  }

  function labelOf(el) {
    return (
      el.getAttribute("aria-label") ||
      el.getAttribute("data-tooltip") ||
      el.getAttribute("title") ||
      ""
    ).toLowerCase();
  }

  function findButton(match) {
    const nodes = document.querySelectorAll(
      'button, div[role="button"], [data-is-muted]',
    );
    for (const el of nodes) {
      if (!visible(el)) continue;
      if (match(el, labelOf(el))) {
        return el.closest("button, div[role='button']") || el;
      }
    }
    return null;
  }

  function findMuteButton() {
    return findButton((el, label) => {
      const isCamera =
        label.includes("camera") ||
        label.includes("video") ||
        label.includes("webcam");
      const isMic =
        label.includes("microphone") ||
        label.includes("mic ") ||
        label.endsWith(" mic") ||
        (el.hasAttribute("data-is-muted") && !isCamera);
      return !isCamera && isMic;
    });
  }

  function findCameraButton() {
    return findButton((_el, label) => {
      const cameraWord =
        label.includes("camera") ||
        label.includes("webcam") ||
        (label.includes("video") && !label.includes("layout"));
      return (
        cameraWord &&
        !label.includes("microphone") &&
        (label.includes("turn on") ||
          label.includes("turn off") ||
          label.includes("camera is") ||
          label.includes("video is"))
      );
    });
  }

  function findReactionsToggle() {
    return findButton((_el, label) => {
      return (
        label.includes("send a reaction") ||
        label.includes("send reaction") ||
        label === "reactions" ||
        label.includes("emoji")
      );
    });
  }

  function readMuted(btn) {
    if (!btn) return null;
    const host = btn.hasAttribute("data-is-muted")
      ? btn
      : btn.querySelector("[data-is-muted]") || btn;
    if (host.hasAttribute("data-is-muted")) {
      return host.getAttribute("data-is-muted") === "true";
    }
    const label = labelOf(btn);
    if (
      label.includes("turn on microphone") ||
      label.includes("unmute") ||
      label.includes("microphone is off")
    ) {
      return true;
    }
    if (
      label.includes("turn off microphone") ||
      label.includes("microphone is on")
    ) {
      return false;
    }
    return null;
  }

  function readCameraOn(btn) {
    if (!btn) return null;
    const label = labelOf(btn);
    if (
      label.includes("turn on camera") ||
      label.includes("turn on video") ||
      label.includes("camera is off") ||
      label.includes("video is off")
    ) {
      return false;
    }
    if (
      label.includes("turn off camera") ||
      label.includes("turn off video") ||
      label.includes("camera is on") ||
      label.includes("video is on")
    ) {
      return true;
    }
    return null;
  }

  function findHandButton() {
    return findButton((_el, label) => {
      return (
        label.includes("raise hand") ||
        label.includes("lower hand") ||
        label.includes("hand is raised")
      );
    });
  }

  function readHandRaised(btn) {
    if (!btn) return false;
    const label = labelOf(btn);
    if (label.includes("lower hand") || label.includes("hand is raised")) {
      return true;
    }
    if (btn.getAttribute("aria-pressed") === "true") return true;
    return false;
  }

  function readMeetingTitle() {
    const el = document.querySelector("[data-meeting-title]");
    if (el) {
      const t = (el.getAttribute("data-meeting-title") || el.textContent || "").trim();
      if (t) return t.slice(0, 31);
    }
    const raw = (document.title || "").replace(/^Meet\s*[-–—]\s*/i, "").trim();
    if (raw && raw.toLowerCase() !== "google meet") return raw.slice(0, 31);
    return "";
  }

  function readParticipantCount() {
    const badge = document.querySelector(".uGOf1d");
    if (badge && visible(badge)) {
      const m = (badge.textContent || "").match(/\d+/);
      if (m) return Math.min(255, Number(m[0]));
    }
    const peopleBtn = findButton((_el, label) => {
      return (
        label.includes("show everyone") ||
        label.includes("people") ||
        label.includes("participants")
      );
    });
    if (peopleBtn) {
      const label = labelOf(peopleBtn);
      const m = label.match(/(\d+)/);
      if (m) return Math.min(255, Number(m[1]));
      const txt = (peopleBtn.textContent || "").match(/\b(\d+)\b/);
      if (txt) return Math.min(255, Number(txt[1]));
    }
    const tiles = document.querySelectorAll("[data-participant-id], [data-requested-participant-id]");
    return Math.min(255, tiles.length);
  }

  function readPresenting() {
    const btn = findButton((_el, label) => {
      return (
        label.includes("stop presenting") ||
        label.includes("you are presenting") ||
        label.includes("is presenting")
      );
    });
    if (btn) return true;
    const txt = document.querySelector("[data-is-presenting='true']");
    return Boolean(txt);
  }

  function cleanName(name) {
    return String(name || "")
      .replace(/\s*\(you\)\s*$/i, " (You)")
      .replace(/\s+/g, " ")
      .trim()
      .slice(0, 31);
  }

  function tileName(tile) {
    if (!tile) return "";
    const selfName = tile.querySelector("[data-self-name]");
    if (selfName && selfName.textContent.trim()) return cleanName(selfName.textContent);
    const label = tile.querySelector("[aria-label][data-tooltip], .zWGUib, .ZjFb7c, [jsslot] span");
    if (label && label.textContent.trim() && label.textContent.trim().length < 48) {
      return cleanName(label.textContent);
    }
    const aria = tile.getAttribute("aria-label") || "";
    if (aria && aria.length < 48) return cleanName(aria);
    return "";
  }

  function readActiveSpeaker() {
    // 1. Live captions (most reliable when turned on in Meet)
    const capRegion = document.querySelector('[aria-label="Captions"], [jsname="dsyhDe"]');
    if (capRegion && visible(capRegion)) {
      const speakers = capRegion.querySelectorAll(".NWpY1d, .zs7s8d, [data-speaker-name]");
      if (speakers.length) {
        const lastSpk = speakers[speakers.length - 1];
        const name = cleanName(lastSpk.getAttribute("data-speaker-name") || lastSpk.textContent);
        if (name) return name;
      }
    }
    // 2. Active-speaker indicator inside participant tiles (speaking audio bars / ring)
    const tiles = document.querySelectorAll("[data-participant-id], [data-requested-participant-id]");
    for (const tile of tiles) {
      if (!visible(tile)) continue;
      // Google Meet marks speaking tiles with animated audio-level bars or speaking border classes
      const speakingBar = tile.querySelector(
        '[jsname="giiMnc"]:not([style*="display: none"]), .IisKdb, .kssMZb, [aria-label*="speaking" i], [aria-label*="talking" i]',
      );
      if (speakingBar && visible(speakingBar)) {
        const rect = speakingBar.getBoundingClientRect();
        if (rect.width > 0 && rect.height > 0) {
          const name = tileName(tile);
          if (name) return name;
        }
      }
    }
    return "";
  }

  function snapshot() {
    const muteBtn = findMuteButton();
    const camBtn = findCameraButton();
    const handBtn = findHandButton();
    const muted = readMuted(muteBtn);
    const cameraOn = readCameraOn(camBtn);
    const inCall =
      (Boolean(muteBtn) && muted !== null) ||
      (Boolean(camBtn) && cameraOn !== null);
    return {
      inCall,
      muted,
      cameraOn,
      handRaised: inCall ? readHandRaised(handBtn) : false,
      presenting: inCall ? readPresenting() : false,
      participants: inCall ? readParticipantCount() : 0,
      speaker: inCall ? readActiveSpeaker() : "",
      title: inCall ? readMeetingTitle() : "",
    };
  }

  function toggleHand() {
    const btn = findHandButton();
    if (!btn) return false;
    btn.click();
    return true;
  }

  function toggleMute() {
    const btn = findMuteButton();
    if (!btn) return false;
    btn.click();
    return true;
  }

  function toggleCamera() {
    const btn = findCameraButton();
    if (!btn) return false;
    btn.click();
    return true;
  }

  function emojiOf(el) {
    const bits = [
      el.getAttribute("data-emoji"),
      el.getAttribute("aria-label"),
      el.getAttribute("alt"),
      el.querySelector("img") && el.querySelector("img").alt,
      el.textContent,
    ]
      .filter(Boolean)
      .join(" ");
    return bits;
  }

  function reactionButtons() {
    return [...document.querySelectorAll('button, [role="button"]')].filter(
      (btn) => {
        if (!visible(btn)) return false;
        const text = emojiOf(btn);
        return REACTIONS.some((emoji) => text.includes(emoji));
      },
    );
  }

  function findReactionButton(index) {
    const emoji = REACTIONS[index];
    const name = REACTION_NAMES[index];
    const buttons = reactionButtons();
    return (
      buttons.find((btn) => emojiOf(btn).includes(emoji)) ||
      buttons.find((btn) => labelOf(btn).includes(name)) ||
      null
    );
  }

  function wait(ms) {
    return new Promise((resolve) => setTimeout(resolve, ms));
  }

  async function sendReaction(index) {
    if (index < 0 || index >= REACTIONS.length) return false;
    let btn = findReactionButton(index);
    const toggle = findReactionsToggle();
    if (!btn && toggle) {
      toggle.click();
      for (let i = 0; i < 8 && !btn; i++) {
        await wait(80);
        btn = findReactionButton(index);
      }
    }
    if (!btn) return false;
    btn.click();
    return true;
  }

  let last = "";
  function publish() {
    const state = snapshot();
    const key = [
      state.inCall,
      state.muted,
      state.cameraOn,
      state.handRaised,
      state.presenting,
      state.participants,
      state.speaker,
      state.title,
    ].join("|");
    if (key === last) return;
    last = key;
    chrome.runtime
      .sendMessage({ type: "meet-state", ...state })
      .catch(() => {});
  }

  async function snapshotAfterChange(before) {
    for (let i = 0; i < 8; i++) {
      await wait(40);
      const next = snapshot();
      if (next.muted !== before.muted || next.cameraOn !== before.cameraOn) {
        return next;
      }
    }
    return snapshot();
  }

  const PROMPT_ID = "meet-fob-prompt";

  function hidePrompt() {
    const existing = document.getElementById(PROMPT_ID);
    if (existing) existing.remove();
  }

  function showPrompt() {
    if (document.getElementById(PROMPT_ID)) return;
    const banner = document.createElement("div");
    banner.id = PROMPT_ID;
    banner.setAttribute("role", "dialog");
    banner.setAttribute("aria-label", "Meet Fob controls");
    banner.style.cssText = [
      "position:fixed",
      "z-index:2147483647",
      "left:50%",
      "bottom:24px",
      "transform:translateX(-50%)",
      "display:flex",
      "gap:12px",
      "align-items:center",
      "padding:12px 16px",
      "border-radius:16px",
      "background:#14181e",
      "color:#f4f7fb",
      "font:650 14px/1.4 Avenir Next,Segoe UI,sans-serif",
      "box-shadow:0 12px 32px rgba(0,0,0,.35)",
    ].join(";");
    const glyph = document.createElement("span");
    glyph.setAttribute("aria-hidden", "true");
    glyph.style.cssText =
      "position:relative;width:44px;height:36px;flex:0 0 auto";
    const windowEl = document.createElement("span");
    windowEl.style.cssText =
      "position:absolute;left:8px;top:0;width:28px;height:22px;border-radius:8px;background:#1a2330";
    const head = document.createElement("span");
    head.style.cssText =
      "position:absolute;left:16px;top:4px;width:10px;height:10px;border-radius:50%;background:#e8eef5";
    const shoulders = document.createElement("span");
    shoulders.style.cssText =
      "position:absolute;left:13px;top:14px;width:16px;height:6px;border-radius:6px;background:#c5d0dc";
    const phoneL = document.createElement("span");
    phoneL.style.cssText =
      "position:absolute;left:12px;top:24px;width:8px;height:8px;border-radius:50%;background:#f4f7fb";
    const phoneBar = document.createElement("span");
    phoneBar.style.cssText =
      "position:absolute;left:18px;top:26px;width:10px;height:4px;border-radius:2px;background:#f4f7fb";
    const phoneR = document.createElement("span");
    phoneR.style.cssText =
      "position:absolute;left:26px;top:24px;width:8px;height:8px;border-radius:50%;background:#f4f7fb";
    const live = document.createElement("span");
    live.style.cssText =
      "position:absolute;right:4px;top:0;width:8px;height:8px;border-radius:50%;background:#f4c400";
    glyph.append(windowEl, shoulders, head, phoneL, phoneBar, phoneR, live);
    const text = document.createElement("span");
    text.textContent = "Switch Meet Fob to Google Meet controls?";
    const yes = document.createElement("button");
    yes.type = "button";
    yes.textContent = "Yes";
    yes.style.cssText =
      "min-height:36px;border:0;border-radius:10px;padding:8px 14px;background:#0f9d58;color:#fff;font:inherit;cursor:pointer";
    const no = document.createElement("button");
    no.type = "button";
    no.textContent = "No";
    no.style.cssText =
      "min-height:36px;border:0;border-radius:10px;padding:8px 14px;background:#3a4350;color:#fff;font:inherit;cursor:pointer";
    yes.addEventListener("click", () => {
      hidePrompt();
      chrome.runtime.sendMessage({ type: "meet-prompt-yes" }).catch(() => {});
    });
    no.addEventListener("click", () => {
      hidePrompt();
      chrome.runtime.sendMessage({ type: "meet-prompt-no" }).catch(() => {});
    });
    banner.append(glyph, text, yes, no);
    document.documentElement.append(banner);
  }

  chrome.runtime.onMessage.addListener((msg, _sender, sendResponse) => {
    if (!msg || !msg.type) return false;
    if (msg.type === "meet-prompt-show") {
      showPrompt();
      sendResponse({ ok: true });
      return true;
    }
    if (msg.type === "meet-prompt-hide") {
      hidePrompt();
      sendResponse({ ok: true });
      return true;
    }
    if (msg.type === "meet-toggle") {
      const before = snapshot();
      const ok = toggleMute();
      void snapshotAfterChange(before).then((state) => {
        sendResponse({ ok, ...state });
      });
      return true;
    }
    if (msg.type === "meet-camera") {
      const before = snapshot();
      const ok = toggleCamera();
      void snapshotAfterChange(before).then((state) => {
        sendResponse({ ok, ...state });
      });
      return true;
    }
    if (msg.type === "meet-hand") {
      const before = snapshot();
      const ok = toggleHand();
      void snapshotAfterChange(before).then((state) => {
        sendResponse({ ok, ...state });
      });
      return true;
    }
    if (msg.type === "meet-react") {
      void sendReaction(Number(msg.index)).then((ok) => {
        sendResponse({ ok, ...snapshot() });
      });
      return true;
    }
    if (msg.type === "meet-query") {
      sendResponse(snapshot());
      return true;
    }
    return false;
  });

  publish();
  setInterval(publish, POLL_MS);
})();

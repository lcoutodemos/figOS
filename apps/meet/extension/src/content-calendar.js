/**
 * Calendar tab helper: in-page Alerts and desktop Notification hooks.
 * Calendar has no public reminder event; selectors can break if the DOM changes.
 */
(() => {
  const SOURCE = "meet-fob-calendar";
  const POLL_MS = 400;
  let lastKey = "";
  let notifyHold = false;

  function visible(el) {
    if (!el) return false;
    const style = window.getComputedStyle(el);
    return style.display !== "none" && style.visibility !== "hidden";
  }

  function textOf(el) {
    return ((el && (el.innerText || el.textContent)) || "")
      .replace(/\s+/g, " ")
      .trim();
  }

  function findAlertRoot() {
    const nodes = document.querySelectorAll(
      '[role="alertdialog"], [role="dialog"], [role="alert"]',
    );
    for (const el of nodes) {
      if (!visible(el)) continue;
      const lower = textOf(el).toLowerCase();
      if (!lower.includes("dismiss")) continue;
      if (
        lower.includes("snooze") ||
        lower.includes("minute") ||
        lower.includes("starting") ||
        lower.includes("reminder") ||
        /\bnow\b/.test(lower)
      ) {
        return el;
      }
    }
    return null;
  }

  function parseDomAlert(root) {
    const text = textOf(root);
    const lines = text
      .split(/Dismiss|Snooze/i)
      .map((line) => line.trim())
      .filter(Boolean);
    const title =
      lines.find(
        (line) =>
          !/^(dismiss|snooze|close)$/i.test(line) &&
          !/^in \d+/i.test(line) &&
          !/starting now|happening now/i.test(line),
      ) || "Calendar event";
    return { title, detail: text };
  }

  function publish(alert) {
    const key = alert ? `${alert.title}:${alert.detail}` : "";
    if (key === lastKey) return;
    lastKey = key;
    if (!alert) {
      chrome.runtime.sendMessage({ type: "calendar-alert-clear" }).catch(() => {});
      return;
    }
    chrome.runtime
      .sendMessage({
        type: "calendar-alert",
        title: alert.title,
        detail: alert.detail,
      })
      .catch(() => {});
  }

  function scan() {
    const root = findAlertRoot();
    if (root) {
      notifyHold = false;
      publish(parseDomAlert(root));
      return;
    }
    if (!notifyHold && lastKey) publish(null);
  }

  window.addEventListener("message", (event) => {
    if (event.source !== window || !event.data || event.data.source !== SOURCE) {
      return;
    }
    if (event.data.kind !== "notification") return;
    notifyHold = true;
    lastKey = "";
    publish({
      title: event.data.title,
      detail: event.data.body || event.data.title,
    });
  });

  chrome.runtime.onMessage.addListener((msg, _sender, sendResponse) => {
    if (!msg || msg.type !== "calendar-alert-dismiss") return false;
    notifyHold = false;
    const root = findAlertRoot();
    if (root) {
      const buttons = root.querySelectorAll("button, [role='button']");
      for (const btn of buttons) {
        if (textOf(btn).toLowerCase() === "dismiss") {
          btn.click();
          sendResponse({ ok: true });
          return true;
        }
      }
    }
    publish(null);
    sendResponse({ ok: true });
    return true;
  });

  setInterval(scan, POLL_MS);
})();

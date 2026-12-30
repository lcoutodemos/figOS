/** Parse and prioritize Google Calendar alerts for the Meet Fob helper. */

import {
  MODE_CALENDAR,
  MODE_FACE,
  MODE_MEET,
  MODE_PROMPT,
} from "./protocol.js";

const SKIP_TITLE =
  /^(google calendar|calendar|notifications?( enabled)?|reminder)$/i;

/**
 * Turn a Calendar notification or in-page alert into a fob payload.
 * @param {string} title
 * @param {string} detail
 * @returns {{ title: string, minutes: number | null } | null}
 */
export function parseCalendarAlert(title, detail) {
  const name = String(title || "").trim();
  const extra = String(detail || "").trim();
  if (!name || SKIP_TITLE.test(name)) return null;
  const text = `${name} ${extra}`.toLowerCase();
  if (
    text.includes("notifications enabled") ||
    text.includes("allow notifications")
  ) {
    return null;
  }
  return { title: name.slice(0, 29), minutes: parseMinutes(extra || name) };
}

/**
 * Minutes until the event, or null when the alert text has no timing.
 * @param {string} text
 * @returns {number | null}
 */
export function parseMinutes(text) {
  const value = String(text || "").toLowerCase();
  if (
    /\b(now|starting now|started|happening now)\b/.test(value) ||
    /\bin 0 minutes?\b/.test(value)
  ) {
    return 0;
  }
  const match = value.match(/\bin\s+(\d+)\s*(minutes?|mins?|hours?|hrs?)\b/);
  if (!match) return null;
  const count = Number(match[1]);
  if (!Number.isInteger(count)) return null;
  if (match[2].startsWith("hour") || match[2].startsWith("hr")) {
    return count * 60;
  }
  return count;
}

/**
 * Short countdown label for the round calendar card.
 * @param {number | null | undefined} minutes
 * @returns {string}
 */
export function calendarMinutesLabel(minutes) {
  if (minutes === 0) return "now";
  if (minutes === 1) return "in 1 min";
  if (typeof minutes === "number" && minutes > 1) return `in ${minutes} min`;
  return "soon";
}

/**
 * Face until a call is confirmed, Prompt while asking, Meet after Yes.
 * A Calendar alert shows only while no Meet call owns the fob.
 * @param {{ meetCallActive?: boolean, meetDecision?: string | null, calendarAlert?: object | null }} state
 * @returns {number}
 */
export function helperMode(state) {
  const meetCallActive = Boolean(state && state.meetCallActive);
  const meetDecision = state ? state.meetDecision : null;
  if (meetCallActive && meetDecision === "yes") return MODE_MEET;
  if (meetCallActive && meetDecision !== "no") return MODE_PROMPT;
  if (state && state.calendarAlert) return MODE_CALENDAR;
  return MODE_FACE;
}

/**
 * True when a Calendar dialog looks like an event alert, not Settings.
 * @param {string} text
 * @returns {boolean}
 */
export function looksLikeCalendarAlert(text) {
  const value = String(text || "").toLowerCase();
  if (!value.includes("dismiss")) return false;
  return (
    value.includes("snooze") ||
    value.includes("minute") ||
    value.includes("starting") ||
    value.includes("reminder") ||
    /\bnow\b/.test(value)
  );
}

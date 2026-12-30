/**
 * Delay before the next GATT reconnect attempt.
 * @param {number} attempt Zero-based retry count.
 * @returns {number} Milliseconds to wait.
 */
export function reconnectDelayMs(attempt) {
  const n = Number.isFinite(attempt) ? Math.max(0, Math.floor(attempt)) : 0;
  return Math.min(4000, 400 * 2 ** Math.min(n, 4));
}

/**
 * True when the session tab should retry a previously chosen fob.
 * @param {{device: object|null, connecting: boolean, flashing: boolean}} state
 * @returns {boolean}
 */
export function shouldAutoReconnect(state) {
  return Boolean(state && state.device) && !state.connecting && !state.flashing;
}

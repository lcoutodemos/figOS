// Improv Wi-Fi over serial, the host's side (https://www.improv-wifi.com/serial/); the firmware's is core/improv.c
// (design/os/wifi-setup.md). Tested against a fake device (test/improv.test.mjs) and the board.

const MAGIC = [0x49, 0x4d, 0x50, 0x52, 0x4f, 0x56];        // "IMPROV"
export const TYPE = { STATE: 1, ERROR: 2, RPC: 3, RESULT: 4 };
export const STATE = { READY: 2, PROVISIONING: 3, PROVISIONED: 4 };
export const RPC = { WIFI: 1, GET_STATE: 2, INFO: 3, SCAN: 4 };
export const ERRORS = { 1: "the board didn't understand the request", 2: "the board doesn't know this request", 3: "the board couldn't join that network: check its name and the password", 255: "the board is busy: its hotspot may be on, or it's joining a network" };

export function packet(type, data) {
  if (data.length > 255) throw new Error("an Improv packet is at most 255 bytes of data");
  const p = [...MAGIC, 1, type, data.length, ...data];
  p.push(p.reduce((a, b) => (a + b) & 255, 0));
  return Uint8Array.from(p);
}

export function wifiRequest(ssid, password) {
  const e = new TextEncoder(), s = e.encode(ssid), w = e.encode(password);
  if (!s.length || s.length > 32) throw new Error("a network's name is 1 to 32 bytes");
  if (w.length > 63 || (w.length && w.length < 8)) throw new Error("a Wi-Fi password is 8 to 63 characters (none for an open network)");
  const body = [s.length, ...s, w.length, ...w];
  return packet(TYPE.RPC, [RPC.WIFI, body.length, ...body]);
}

/** Feeds bytes that mix log text and packets; each whole packet with a right checksum goes to onPacket(type, data). */
export function reader(onPacket) {
  let buf = [];
  return (bytes) => {
    buf.push(...bytes);
    for (;;) {
      const at = buf.findIndex((_, i) => MAGIC.every((m, k) => buf[i + k] === m));
      if (at < 0) { buf = buf.slice(-5); return; }
      if (buf.length < at + 10) { buf = buf.slice(at); return; }
      const len = buf[at + 8], end = at + 9 + len;
      if (buf.length <= end) { buf = buf.slice(at); return; }
      const sum = buf.slice(at, end).reduce((a, b) => (a + b) & 255, 0);
      if (sum === buf[end] && buf[at + 6] === 1) onPacket(buf[at + 7], Uint8Array.from(buf.slice(at + 9, end)));
      buf = buf.slice(sum === buf[end] ? end + 1 : at + 1);
    }
  };
}

/** Sends the network and waits for the end. write(bytes), subscribe(fn) → unsubscribe. Resolves with the URL the board
 *  gave, rejects with a sentence. The password stays in this function: it's never logged. */
export function provision({ write, subscribe, timeoutMs = 30000 }, ssid, password) {
  return new Promise((resolve, reject) => {
    let stop = () => {};
    const done = (f, v) => { clearTimeout(timer); stop(); f(v); };
    const timer = setTimeout(() => done(reject, new Error("the board didn't answer in time")), timeoutMs);
    const feed = reader((type, data) => {
      if (type === TYPE.ERROR && data[0]) done(reject, new Error(ERRORS[data[0]] ?? ERRORS[255]));
      if (type === TYPE.RESULT && data[0] === RPC.WIFI) {
        const n = data[2] ?? 0;
        done(resolve, n ? new TextDecoder().decode(data.subarray(3, 3 + n)) : "");
      }
    });
    stop = subscribe(feed);
    write(wifiRequest(ssid, password));
  });
}

/** The strings of an RPC result: [command, length, (len, bytes)…]. */
export function strings(data) {
  const out = [];
  for (let i = 2; i < data.length; i += 1 + data[i]) out.push(new TextDecoder().decode(data.subarray(i + 1, i + 1 + data[i])));
  return out;
}

/** One request; resolves with what done(type, data) returns (anything but undefined), or null after timeoutMs. */
function ask({ write, subscribe }, bytes, done, timeoutMs) {
  return new Promise((resolve) => {
    let stop = () => {};
    const timer = setTimeout(() => { stop(); resolve(null); }, timeoutMs);
    stop = subscribe(reader((t, d) => {
      const r = done(t, d);
      if (r !== undefined) { clearTimeout(timer); stop(); resolve(r); }
    }));
    write(bytes);
  });
}

/** The board's state (STATE.READY, PROVISIONED…), or null: no answer (still starting, or no Improv in its firmware). */
export const getState = (dev, timeoutMs = 1000) =>
  ask(dev, packet(TYPE.RPC, [RPC.GET_STATE, 0]), (t, d) => (t === TYPE.STATE ? d[0] : undefined), timeoutMs);

/** [firmware, version, chip, device name], or null. */
export const getInfo = (dev, timeoutMs = 2000) =>
  ask(dev, packet(TYPE.RPC, [RPC.INFO, 0]), (t, d) => (t === TYPE.RESULT && d[0] === RPC.INFO ? strings(d) : undefined), timeoutMs);

/** The networks the board sees, strongest first: [{ ssid, rssi, secure }]; [] when it can't scan now. */
export function scan(dev, timeoutMs = 12000) {
  const nets = [];
  return ask(dev, packet(TYPE.RPC, [RPC.SCAN, 0]), (t, d) => {
    if (t === TYPE.ERROR && d[0]) return [];
    if (t !== TYPE.RESULT || d[0] !== RPC.SCAN) return undefined;
    const s = strings(d);
    if (!s.length) return nets;
    if (s.length >= 3) {
        const net = { ssid: s[0], rssi: Number(s[1]), secure: s[2] === "YES" };
        const at = nets.findIndex((n) => n.ssid === net.ssid);
        if (at < 0) nets.push(net);
        else if (net.rssi > nets[at].rssi) nets[at] = net;
        nets.sort((a, b) => b.rssi - a.rssi);
      }
    return undefined;
  }, timeoutMs).then((r) => r ?? nets);
}

/** A Web Serial port as an Improv device: { write, subscribe, close }. The board's console runs at any baud rate. */
export async function serialDevice(port) {
  await port.open({ baudRate: 115200 });
  const subs = new Set();
  const writer = port.writable.getWriter();
  const rd = port.readable.getReader();
  let open = true;
  (async () => {
    try {
      while (open) {
        const { value, done } = await rd.read();
        if (done) break;
        for (const f of subs) f(value);
      }
    } catch { /* the port went away (the board restarted): close() is the caller's */ }
  })();
  return {
    write: (b) => writer.write(b),
    subscribe: (f) => { subs.add(f); return () => subs.delete(f); },
    close: async () => { open = false; try { await rd.cancel(); } catch {} rd.releaseLock(); writer.releaseLock(); await port.close().catch(() => {}); },
  };
}

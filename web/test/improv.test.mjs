import test from "node:test";
import assert from "node:assert/strict";
import { packet, wifiRequest, reader, provision, getState, getInfo, scan, strings, TYPE, RPC, STATE } from "../improv.js";

test("scan keeps the strongest result for an SSID, strongest first", async () => {
  const d = device((_, f) => { f(res(RPC.SCAN, "Home", "-70", "YES")); f(res(RPC.SCAN, "Cafe", "-60", "NO")); f(res(RPC.SCAN, "Home", "-48", "YES")); f(res(RPC.SCAN)); });
  assert.deepEqual(await scan(d, 100), [{ ssid: "Home", rssi: -48, secure: true }, { ssid: "Cafe", rssi: -60, secure: false }]);
});
test("a packet: the published layout and checksum", () => {
  const p = packet(TYPE.RPC, [RPC.GET_STATE, 0]);
  assert.deepEqual([...p.subarray(0, 10)], [0x49, 0x4d, 0x50, 0x52, 0x4f, 0x56, 1, 3, 2, 2]);
  assert.equal(p[p.length - 1], [...p.subarray(0, -1)].reduce((a, b) => (a + b) & 255, 0));
});
test("the Wi-Fi request", () => {
  const p = wifiRequest("ab", "xyzxyzxy");
  assert.deepEqual([...p.subarray(9, 11)], [RPC.WIFI, 12]);
  assert.deepEqual([...p.subarray(11, -1)], [2, 97, 98, 8, ...new TextEncoder().encode("xyzxyzxy")]);
  assert.equal(wifiRequest("open", "").length, 9 + 2 + 6 + 1);
  assert.throws(() => wifiRequest("a".repeat(33), ""));
  assert.throws(() => wifiRequest("", "password1"));
  assert.throws(() => wifiRequest("ab", "short"));
});
test("packets among log text, split across reads; a bad one dropped", () => {
  const got = [];
  const feed = reader((t, d) => got.push([t, [...d]]));
  const good = packet(TYPE.STATE, [2]), bad = packet(TYPE.STATE, [3]);
  bad[bad.length - 1] ^= 1;
  const bytes = [...new TextEncoder().encode("I (123) boot\n"), ...bad, 10, ...good, 10];
  for (let i = 0; i < bytes.length; i += 3) feed(bytes.slice(i, i + 3));
  assert.deepEqual(got, [[TYPE.STATE, [2]]]);
});

const device = (answer) => {
  let fn;
  return { write: (b) => setTimeout(() => answer(b, fn)), subscribe: (f) => { fn = f; return () => { fn = null; }; }, timeoutMs: 100 };
};
test("provision: a URL back", async () => {
  const url = new TextEncoder().encode("http://x");
  const d = device((_, f) => f(packet(TYPE.RESULT, [RPC.WIFI, url.length + 1, url.length, ...url])));
  assert.equal(await provision(d, "a", "bbbbbbbb"), "http://x");
});
test("provision: can't join", async () => {
  await assert.rejects(provision(device((_, f) => f(packet(TYPE.ERROR, [3]))), "a", "bbbbbbbb"), /couldn't join/);
});
test("provision: no answer", async () => {
  await assert.rejects(provision(device(() => {}), "a", "bbbbbbbb"), /in time/);
});

const res = (cmd, ...ss) => {
  const body = ss.flatMap((x) => { const b = [...new TextEncoder().encode(x)]; return [b.length, ...b]; });
  return packet(TYPE.RESULT, [cmd, body.length, ...body]);
};
test("the state, the device's information", async () => {
  assert.equal(await getState(device((_, f) => f(packet(TYPE.STATE, [STATE.PROVISIONED]))), 100), STATE.PROVISIONED);
  assert.equal(await getState(device(() => {}), 50), null);
  assert.deepEqual(await getInfo(device((_, f) => f(res(RPC.INFO, "figOS", "0.1.0", "ESP32-S3", "figOS-772A"))), 100), ["figOS", "0.1.0", "ESP32-S3", "figOS-772A"]);
  assert.deepEqual(strings(Uint8Array.from([1, 0])), []);
});
test("scan: one result a network, then an empty one", async () => {
  const d = device((_, f) => { f(res(RPC.SCAN, "Home", "-48", "YES")); f(res(RPC.SCAN, "Café", "-70", "NO")); f(res(RPC.SCAN)); });
  assert.deepEqual(await scan(d, 100), [{ ssid: "Home", rssi: -48, secure: true }, { ssid: "Café", rssi: -70, secure: false }]);
  assert.deepEqual(await scan(device((_, f) => f(packet(TYPE.ERROR, [255]))), 100), []);
});
test("provision: an empty result is a join without a URL", async () => {
  assert.equal(await provision(device((_, f) => { f(packet(TYPE.STATE, [3])); f(packet(TYPE.RESULT, [RPC.WIFI, 0])); }), "a", "b".repeat(8)), "");
});

// The page in Chromium with a fake board: the loader module and Web Serial are replaced, so nothing real is written.
// It checks that an install keeps the release and the board it started with while the rest of the page is used, and
// that a release whose partition table isn't its manifest's is refused. Needs Playwright:
//   npm install --no-save playwright && npx playwright install chromium   (or PLAYWRIGHT=/path/to/node_modules/playwright)
//   node web/test/flasher.browser.mjs
import { createRequire } from "node:module";
import { createHash } from "node:crypto";
import { readFileSync, writeFileSync, mkdtempSync, mkdirSync } from "node:fs";
import { join, extname } from "node:path";
import { tmpdir } from "node:os";

const req = createRequire(import.meta.url);
const pw = req(process.env.PLAYWRIGHT ?? "playwright");
const WEB = new URL("..", import.meta.url).pathname;
const SITE = "http://localhost:8123/";        // localhost is a secure context, as the real site is (crypto.subtle)

// a release folder from a real board's manifest (test/fixtures), its images replaced by bytes of the same sizes
function release(dir, board, { firmware = 1, tableOf = (p) => p } = {}) {
  // The StopWatch uses the CrowPanel's 16 MB layout. Generate its test images below.
  const fixture = board === "m5stack-stopwatch" ? "crowpanel-1.28" : board;
  const m = JSON.parse(readFileSync(new URL(`fixtures/${fixture}.json`, import.meta.url)));
  if (board !== fixture) m.board = { ...m.board, id: board, name: "M5Stack StopWatch (C152)" };
  mkdirSync(dir, { recursive: true });
  for (const i of m.images) {
    let bytes;
    if (i.offset === 0x8000) {
      bytes = new Uint8Array(i.size).fill(0xff);
      const v = new DataView(bytes.buffer);
      tableOf(m.partitions).forEach((p, k) => {
        bytes.set([0xaa, 0x50, p.type === "app" ? 0 : 1, p.subtype], k * 32);
        v.setUint32(k * 32 + 4, p.offset, true); v.setUint32(k * 32 + 8, p.size, true);
        bytes.fill(0, k * 32 + 12, k * 32 + 32); bytes.set(new TextEncoder().encode(p.label), k * 32 + 12);
      });
    } else bytes = new Uint8Array(i.size).fill(i.offset === 0x20000 ? firmware : 7);
    writeFileSync(join(dir, i.path), bytes);
    i.sha256 = createHash("sha256").update(bytes).digest("hex");
    i.md5 = createHash("md5").update(Buffer.concat([bytes, Buffer.alloc(i.padded_size - i.size, 0xff)])).digest("hex");
  }
  writeFileSync(join(dir, "manifest.json"), JSON.stringify(m));
  return m;
}
const tmp = mkdtempSync(join(tmpdir(), "figos-flasher-"));
const ws = release(join(tmp, "ws"), "waveshare-amoled-1.75c", { firmware: 1 });
release(join(tmp, "crow"), "crowpanel-1.28", { firmware: 2 });
const watch = release(join(tmp, "watch"), "m5stack-stopwatch", { firmware: 3 });
release(join(tmp, "bad"), "waveshare-amoled-1.75c", { tableOf: (ps) => ps.map((p) => (p.label === "nvs" ? { ...p, size: 0x5000 } : p)) });

const FAKE = `
export class Transport {
  constructor(port) { this.device = port; }
  async disconnect() { window.__log.push("disconnect"); if (window.__hold) await new Promise((r) => (window.__letDisconnect = r)); }
}
export class ESPLoader {
  async main() { return "ESP32-S3 (QFN56)"; }
  async detectFlashSize() { return window.__size ?? "32MB"; }
  async readFlash(at, size) {
    if (at === 0x20120 && size === 32) return new TextEncoder().encode("figOS:m5stack-stopwatch".padEnd(32, "\\0"));
    return window.__table ? Uint8Array.from(window.__table) : new Uint8Array(0xc00).fill(0xff);
  }
  async eraseFlash() { window.__log.push("erase"); await new Promise((r) => (window.__eraseDone = r)); }
  async writeFlash(o) { window.__writes = o.fileArray.map((f) => [f.address, f.data.length, f.data[0]]); }
  async flashMd5sum(addr) { return window.__md5[addr]; }
  async after() {}
}`;
const types = { ".html": "text/html", ".js": "text/javascript", ".css": "text/css", ".json": "application/json" };
let failed = 0;
const ok = (c, what) => { console.log(`${c ? "ok  " : "FAIL"} ${what}`); if (!c) failed++; };

const browser = await pw.chromium.launch().catch(() => pw.chromium.launch({ channel: "chrome" }));   // or the installed Chrome
async function page() {
  const p = await browser.newPage();
  p.on("pageerror", (e) => ok(false, `no error on the page (${e.message})`));
  await p.addInitScript(() => {
    window.__log = []; window.__requests = 0;
    const port = { getInfo: () => ({ usbVendorId: 0x303a }) };
    Object.defineProperty(navigator, "serial", { value: { requestPort: async () => { window.__requests++; return port; }, getPorts: async () => [port] } });
  });
  await p.route(SITE + "**", (route) => {
    const path = new URL(route.request().url()).pathname.slice(1);
    if (path.startsWith("vendor/esptool-js")) return route.fulfill({ body: FAKE, contentType: "text/javascript" });
    const file = path.startsWith("releases/latest/") ? join(tmp, "ws", path.slice(16)) : join(WEB, path || "index.html");
    try { return route.fulfill({ body: readFileSync(file), contentType: types[extname(file)] ?? "application/octet-stream" }); }
    catch { return route.fulfill({ status: 404, body: "" }); }
  });
  return p;
}
const disabled = (p, sel) => p.evaluate((s) => document.querySelector(s).disabled, sel);

{
  const p = await page();
  await p.goto(SITE);
  await p.waitForFunction(() => !document.getElementById("release-facts").hidden);
  await p.evaluate((m) => { window.__md5 = Object.fromEntries(m.images.map((i) => [i.offset, i.md5])); }, ws);
  await p.click("#connect");
  await p.waitForFunction(() => !document.querySelector('.mode[data-mode="install"] button').disabled);
  await p.click('.mode[data-mode="install"] button');
  await p.waitForFunction(() => window.__log.includes("erase"));
  // while it erases: another release opened, the erase confirmation typed, Connect for Wi-Fi pressed
  await p.setInputFiles("#pick", join(tmp, "crow"));
  await p.waitForFunction(() => /install is running/.test(document.getElementById("release-note").textContent)).catch(() => {});
  ok(/install is running/.test(await p.textContent("#release-note")), "a release opened during an install is refused");
  await p.fill("#confirm", "erase");
  ok(await disabled(p, '.mode[data-mode="factory"] button'), "typing erase during an install leaves Erase and install off");
  await p.evaluate(() => document.getElementById("wifi-connect").click());
  await p.waitForTimeout(300);
  ok(await p.evaluate(() => window.__requests === 1 && !window.__log.includes("disconnect")), "Connect for Wi-Fi during an install does nothing");
  await p.evaluate(() => window.__eraseDone());
  await p.waitForFunction(() => window.__writes);
  const want = [...ws.images].sort((a, b) => a.offset - b.offset).map((i) => [i.offset, i.size, i.offset === 0x20000 ? 1 : i.offset === 0x8000 ? 0xaa : 7]);
  ok(JSON.stringify(await p.evaluate(() => window.__writes)) === JSON.stringify(want), "it writes the release it started with");
  await p.waitForFunction(() => /Installed/.test(document.getElementById("install-note").textContent)).catch(() => {});
  ok(/Installed/.test(await p.textContent("#install-note")), "the install finishes and reads back right");
  ok(!(await disabled(p, "#wifi-connect")), "Connect for Wi-Fi works again after it");
  await p.close();
}
{
  // a release opened after the board was connected is judged against that board: here another board's release
  const p = await page();
  await p.goto(SITE);
  await p.waitForFunction(() => !document.getElementById("release-facts").hidden);
  await p.click("#connect");
  await p.waitForFunction(() => !document.querySelector('.mode[data-mode="install"] button').disabled);
  await p.setInputFiles("#pick", join(tmp, "crow"));
  await p.waitForFunction(() => /CrowPanel/.test(document.getElementById("board-note").textContent)).catch(() => {});
  ok(/CrowPanel/.test(await p.textContent("#board-note")) && await disabled(p, '.mode[data-mode="install"] button') && await p.evaluate(() => window.__log.includes("disconnect")),
    "a release for another board, opened once the board is connected, is refused for it");
  await p.close();
}
{
  // the page lets go of a board at once: while its port is still closing, nothing can install on it
  const p = await page();
  await p.goto(SITE);
  await p.waitForFunction(() => !document.getElementById("release-facts").hidden);
  await p.click("#connect");
  await p.waitForFunction(() => !document.querySelector('.mode[data-mode="install"] button').disabled);
  await p.evaluate(() => { window.__hold = true; });
  await p.setInputFiles("#pick", join(tmp, "crow"));
  await p.waitForFunction(() => window.__log.includes("disconnect"));
  ok(await disabled(p, '.mode[data-mode="install"] button') && await disabled(p, '.mode[data-mode="update"] button'),
    "a board refused for a new release can't be installed on while its port closes");
  ok((await p.textContent("#face-big")) === "Stopped", "the refusal stays on the face");
  await p.setInputFiles("#pick", join(tmp, "ws"));
  await p.waitForTimeout(500);
  ok(await disabled(p, '.mode[data-mode="install"] button') && !(await disabled(p, "#connect")), "another release opened meanwhile leaves it let go, ready to connect again");
  await p.evaluate(() => window.__letDisconnect());
  await p.close();
}
{
  // Connect for Wi-Fi takes the cable from a connected board: the installs go off with it, and nothing is left
  // half-started (the factory erase can be confirmed after connecting again)
  const p = await page();
  await p.goto(SITE);
  await p.waitForFunction(() => !document.getElementById("release-facts").hidden);
  await p.click("#connect");
  await p.waitForFunction(() => !document.querySelector('.mode[data-mode="install"] button').disabled);
  await p.evaluate(() => { window.__hold = true; document.getElementById("wifi-connect").click(); });
  await p.waitForFunction(() => window.__log.includes("disconnect"));
  ok(await disabled(p, '.mode[data-mode="install"] button') && await disabled(p, '.mode[data-mode="factory"] button'),
    "Connect for Wi-Fi turns the installs off at once");
  await p.evaluate(() => { window.__hold = false; window.__letDisconnect(); });
  await p.click("#connect");
  await p.waitForFunction(() => !document.querySelector('.mode[data-mode="install"] button').disabled);
  await p.fill("#confirm", "erase");
  ok(!(await disabled(p, '.mode[data-mode="factory"] button')), "after connecting again, erase can be confirmed");
  await p.close();
}
{
  const p = await page();
  await p.goto(SITE + "?manifest=releases/none/manifest.json");
  await p.waitForFunction(() => !document.getElementById("pick-label").hidden);
  await p.setInputFiles("#pick", join(tmp, "bad"));
  await p.waitForFunction(() => document.getElementById("release-note").textContent.includes("partition table")).catch(() => {});
  ok(/isn't the one its manifest describes/.test(await p.textContent("#release-note")) && await p.evaluate(() => document.getElementById("release-facts").hidden),
    "a release whose partition table isn't its manifest's is refused");
  await p.close();
}
{
  const p = await page();
  await p.goto(SITE + "?manifest=releases/none/manifest.json");
  await p.waitForFunction(() => !document.getElementById("pick-label").hidden);
  await p.setInputFiles("#pick", join(tmp, "crow"));
  await p.evaluate(() => { window.__size = "16MB"; });
  await p.click("#connect");
  await p.waitForSelector("#model-confirm");
  const install = '.mode[data-mode="install"] button', factory = '.mode[data-mode="factory"] button';
  await p.fill("#confirm", "erase");
  ok(await disabled(p, install) && await disabled(p, factory), "a 16 MB board needs its model confirmed even for a factory install");
  await p.check("#model-confirm");
  ok(!(await disabled(p, install)) && !(await disabled(p, factory)), "the named model unlocks the selected release");
  ok(await disabled(p, '.mode[data-mode="update"] button'), "a blank board cannot update");
  await p.uncheck("#model-confirm");
  ok(await disabled(p, install) && await disabled(p, factory), "withdrawing model confirmation disables writes");
  await p.check("#model-confirm");
  await p.setInputFiles("#pick", join(tmp, "watch"));
  await p.waitForFunction(() => /StopWatch/.test(document.getElementById("model-name").textContent));
  ok(await disabled(p, install) && await disabled(p, factory), "changing to another 16 MB model clears both confirmations");
  await p.evaluate((m) => { window.__md5 = Object.fromEntries(m.images.map((i) => [i.offset, i.md5])); }, watch);
  await p.check("#model-confirm");
  ok(!(await disabled(p, install)) && await disabled(p, factory), "confirming the StopWatch does not also confirm factory erase");
  await p.click(install);
  await p.waitForFunction(() => window.__log.includes("erase"));
  await p.evaluate(() => window.__eraseDone());
  await p.waitForFunction(() => /Installed/.test(document.getElementById("install-note").textContent));
  const written = await p.evaluate(() => window.__writes);
  ok(written.length === 4 && written.some(([off, n, byte]) => off === 0x20000 && byte === 3),
     "the StopWatch install writes and checks the chosen images");
  await p.close();
}
{
  const p = await page();
  await p.goto(SITE + "?manifest=releases/none/manifest.json");
  await p.waitForFunction(() => !document.getElementById("pick-label").hidden);
  await p.setInputFiles("#pick", join(tmp, "watch"));
  const table = watch.images.find((i) => i.offset === 0x8000);
  await p.evaluate((bytes) => { window.__size = "16MB"; window.__table = bytes; },
                   [...readFileSync(join(tmp, "watch", table.path))]);
  await p.click("#connect");
  await p.waitForSelector("#model-confirm");
  const update = '.mode[data-mode="update"] button';
  ok(await disabled(p, update), "a matching layout alone cannot authorize an update");
  await p.check("#model-confirm");
  ok(!(await disabled(p, update)), "confirming the model enables the update");
  await p.setInputFiles("#pick", join(tmp, "crow"));
  await p.waitForFunction(() => window.__log.includes("disconnect"));
  ok(/different board/.test(await p.textContent("#board-note")) && await disabled(p, update) &&
     await p.evaluate(() => !window.__writes && !window.__log.includes("erase")), "a conflicting model blocks every write on a release change");
  await p.close();
}
await browser.close();
process.exit(failed ? 1 : 0);

// The page: a release, a board, one of three installs. The decisions are in plan.js, Improv in improv.js.
import { ESPLoader, Transport } from "./vendor/esptool-js-0.7.0.js";
import { boardName, manifestProblems, releaseProblems, parseTable, installedBoard, assess, planFor } from "./plan.js";
import { serialDevice, getState, getInfo, scan, provision, STATE } from "./improv.js";

const $ = (id) => document.getElementById(id);
const ESPRESSIF = 0x303a, BAUD = 921600, TABLE = [0x8000, 0xc00];
const glass = document.querySelector(".glass");
let release = null;            // { manifest, files: Map(path → bytes) }
let board = null;              // { loader, transport, report }
let busy = false;              // an install is running: it keeps the release and the board it started with

function face(big, small = "", progress = null, tone = "") {
  $("face-big").textContent = big;
  $("face-small").textContent = small;
  glass.dataset.tone = tone;
  if (progress !== null) {
    $("ring").style.strokeDasharray = `${progress * 100} 100`;
    $("ring").classList.toggle("lit", progress > 0);
  }
}
function note(el, text, cls = "") { el.textContent = text; el.className = `note ${cls}`; el.hidden = !text; }
const on = (id, yes) => $(id).classList.toggle("off", !yes);
const hex = (buf) => [...new Uint8Array(buf)].map((b) => b.toString(16).padStart(2, "0")).join("");

// ----- the release: ?manifest=PATH on this site, releases/latest/, or a folder from this computer -----

async function fetched(rel) {
  const r = await fetch(rel);
  if (!r.ok) throw new Error(`${rel}: ${r.status}`);
  return new Uint8Array(await r.arrayBuffer());
}

function manifestUrl() {
  const asked = new URLSearchParams(location.search).get("manifest") ?? "releases/latest/manifest.json";
  const u = new URL(asked, location.href);
  if (u.origin !== location.origin) throw new Error("a manifest from another site isn't accepted");
  return u;
}

async function open(manifest, read) {
  const bad = manifestProblems(manifest);
  if (bad.length) throw new Error(bad.join("; "));
  const files = new Map();
  for (const [i, im] of manifest.images.entries()) {
    note($("release-note"), `Checking ${im.path}…`);
    const bytes = await read(im.path);
    if (bytes.length !== im.size || hex(await crypto.subtle.digest("SHA-256", bytes)) !== im.sha256) throw new Error(`${im.path} doesn't match its SHA-256 in the manifest`);
    files.set(im.path, bytes);
  }
  const wrong = releaseProblems(manifest, files);
  if (wrong.length) throw new Error(wrong.join("; "));
  if (busy) throw new Error("An install is running. Open the release again when it has finished.");
  release = { manifest, files };
  $("r-board").textContent = boardName(manifest);
  $("r-version").textContent = manifest.version;
  $("r-commit").textContent = manifest.commit;
  $("r-idf").textContent = manifest.idf;
  $("r-files").textContent = `${manifest.images.length} images, SHA-256 checked`;
  $("release-facts").hidden = false;
  $("pick-label").hidden = true;
  note($("release-note"), "");
  face("figOS", `${manifest.version}, ready to install`);
  on("s-board", true);
  $("connect").disabled = !navigator.serial;
  // a board connected for the last release is judged again for this one
  if (board) {
    board.report = assess(manifest, board);
    showBoard(board, board.report);
    if (board.report.refuse) await letGo();
  }
}

async function loadFromSite() {
  let url;
  try {
    url = manifestUrl();
    const r = await fetch(url);
    if (!r.ok) throw new Error("none");
    await open(await r.json(), (p) => fetched(new URL(p, url)));
  } catch (e) {
    note($("release-note"), e.message === "none" ? "No release on this site. Open the folder of a downloaded release." : e.message, e.message === "none" ? "" : "warn");
    $("pick-label").hidden = false;
  }
}

$("pick").addEventListener("change", async (ev) => {
  const byName = new Map([...ev.target.files].map((f) => [f.name, f]));
  const read = async (p) => {
    if (!byName.has(p)) throw new Error(`${p} isn't in that folder`);
    return new Uint8Array(await byName.get(p).arrayBuffer());
  };
  try { await open(JSON.parse(new TextDecoder().decode(await read("manifest.json"))), read); }
  catch (e) { note($("release-note"), e.message, "warn"); }
});

// ----- the board -----

/** Lets go of the board at once: nothing can use it from here, though its port closes a moment later. */
function letGo() {
  const b = board;
  board = null;
  $("model-label").hidden = true;
  for (const el of document.querySelectorAll(".mode button")) el.disabled = true;
  $("connect").disabled = !navigator.serial || !release;
  return b ? b.transport.disconnect().catch(() => {}) : Promise.resolve();
}

const STATES = {
  other: "No figOS", figos: "figOS, this layout", "figos-old-layout": "figOS, an older layout",
  "wrong-chip": "Not supported", "small-flash": "Not supported", "other-board": "Another board's release",
};

async function connect() {
  const port = await navigator.serial.requestPort({ filters: [{ usbVendorId: ESPRESSIF }] });
  const transport = new Transport(port);
  const log = { clean() {}, writeLine() {}, write() {} };
  const loader = new ESPLoader({ transport, baudrate: BAUD, terminal: log });
  face("…", "Connecting");
  try {
    let chip;
    try { chip = await loader.main("default_reset"); }
    catch { chip = await loader.main("usb_reset"); }
    const size = await loader.detectFlashSize();
    const mb = /^(\d+)MB$/.exec(size ?? "");
    const flashMb = mb ? Number(mb[1]) : null;
    const bytes = await loader.readFlash(...TABLE);
    if (bytes.length !== TABLE[1]) throw new Error("Incomplete partition table");
    const table = parseTable(bytes);
    const installed = await installedBoard(table, flashMb, (at, size) => loader.readFlash(at, size));
    return { loader, transport, chip, flashMb, table, installed };
  } catch (e) {
    await transport.disconnect().catch(() => {});
    throw e;
  }
}

function allowed(mode) {
  const report = board?.report;
  return !busy && report?.[mode]?.open && (!report.confirmBoard || $("model-confirm").checked) &&
    (mode !== "factory" || $("confirm").value.trim() === "erase");
}

function updateModes() {
  for (const el of document.querySelectorAll(".mode")) el.querySelector("button").disabled = !allowed(el.dataset.mode);
}

function showBoard(b, report) {
  $("b-chip").textContent = b.chip;
  $("b-flash").textContent = b.flashMb === null ? "unknown size" : `${b.flashMb} MB`;
  $("b-state").textContent = STATES[report.state];
  $("board-facts").hidden = false;
  note($("board-note"), report.refuse ?? "", report.refuse ? "warn" : "");
  $("model-confirm").checked = false;
  $("model-label").hidden = !report.confirmBoard;
  $("model-name").textContent = boardName(release.manifest);
  $("confirm").value = "";
  on("s-install", !report.refuse);
  for (const el of document.querySelectorAll(".mode")) {
    const m = report[el.dataset.mode], why = el.querySelector(".why");
    why.textContent = m?.why ?? "";
    why.hidden = !m?.why;
  }
  updateModes();
  face(report.refuse ? "Stopped" : "Connected", report.refuse ?? "Choose how to install", 0, report.refuse ? "bad" : "");
}

$("connect").addEventListener("click", async () => {
  $("connect").disabled = true;
  try {
    const b = await connect();
    const report = assess(release.manifest, b);
    board = { ...b, report };
    showBoard(b, report);
    if (report.refuse) await letGo();
  } catch (e) {
    $("connect").disabled = false;
    if (e?.name === "NotFoundError") { face("figOS", "No board chosen"); return; }
    face("Stopped", "No answer from the board", 0, "bad");
    note($("board-note"), "Unplug the board and its battery, plug it in again, and connect again.", "warn");
  }
});

$("confirm").addEventListener("input", updateModes);
$("model-confirm").addEventListener("change", updateModes);

// ----- installing -----

async function install(mode) {
  if (!allowed(mode)) return;
  busy = true;
  const { loader, transport } = board, m = release.manifest, plan = planFor(mode, m);
  for (const b of document.querySelectorAll(".mode button, #connect, #wifi-connect")) b.disabled = true;
  note($("install-note"), "");
  try {
    if (plan.eraseAll) {
      face("Erasing", "This takes up to two minutes", 0);
      await loader.eraseFlash();
    }
    const total = plan.images.reduce((n, i) => n + i.size, 0);
    const before = plan.images.map((_, k) => plan.images.slice(0, k).reduce((n, i) => n + i.size, 0));
    await loader.writeFlash({
      fileArray: plan.images.map((i) => ({ data: release.files.get(i.path), address: i.offset })),
      flashMode: "keep", flashFreq: "keep", flashSize: "keep", eraseAll: false, compress: true,
      reportProgress: (k, written) => {
        const p = (before[k] + written) / total;
        face(`${Math.round(p * 100)}%`, `Writing ${plan.images[k].name}`, p);
      },
    });
    face("Checking", "Reading back what was written", 1);
    for (const i of plan.images) {
      const got = await loader.flashMd5sum(i.offset, i.padded_size);
      if (got !== i.md5) throw new Error(`${i.name} didn't read back right`);
    }
    await loader.after("hard_reset");
    await transport.disconnect();
    board = null;
    face("Done", `figOS ${m.version} is starting on the board`, 1, "ok");
    note($("install-note"), mode === "update" ? "Updated. Your settings and data are on the board." : "Installed. The board shows a tour on its first start.", "good");
    on("s-wifi", true);
    $("connect").disabled = false;
    busy = false;
    $("wifi-connect").disabled = false;
    if (m.improv) wifiAfterInstall(transport.device);
  } catch (e) {
    face("Stopped", e.message, null, "bad");
    note($("install-note"), "The install didn't finish, so the board may not start. Connect again and choose First install or Update.", "warn");
    await transport.disconnect().catch(() => {});
    board = null;
    $("connect").disabled = false;
    busy = false;
    $("wifi-connect").disabled = false;
  }
}

// ----- Wi-Fi: Improv over the same USB cable (improv.js; the firmware's side is core/improv.c) -----

let wifi = null;               // { dev, port }: the board's console, open for Improv

async function wifiClose() {
  if (wifi) { await wifi.dev.close().catch(() => {}); wifi = null; }
}

/** The board on port, answering Improv: waits through its start (it restarts after an install), up to waitS. */
async function wifiOpen(port, waitS) {
  await wifiClose();
  const t0 = Date.now();
  while (Date.now() - t0 < waitS * 1000) {
    try {
      const dev = await serialDevice(port);
      for (let i = 0; i < 4; i++) {
        const st = await getState(dev, 1000);
        if (st !== null) { wifi = { dev, port }; return st; }
      }
      await dev.close();
    } catch { /* not there yet (it restarts and comes back as a new USB device) */ }
    await new Promise((r) => setTimeout(r, 1000));
    const again = (await navigator.serial.getPorts()).find((p) => p.getInfo().usbVendorId === ESPRESSIF);
    if (again) port = again;
  }
  return null;
}

async function wifiShow(st) {
  const info = await getInfo(wifi.dev);
  const name = info?.[3] ?? "The board";
  note($("wifi-result"), st === STATE.PROVISIONED ? `${name} is on Wi-Fi now. Pick another network to change it.` : `${name} isn't on Wi-Fi.`, "");
  face("Wi-Fi", "Looking for networks", null, "");
  let nets = await scan(wifi.dev);
  if (!nets.length) { await new Promise((r) => setTimeout(r, 3000)); nets = await scan(wifi.dev); }   // (it may have been joining)
  const sel = $("wifi-ssid");
  sel.replaceChildren(...nets.map((n) => new Option(`${n.ssid}${n.secure ? "" : " (open)"}`, n.ssid)), new Option("Other network…", ""));
  $("wifi-other-label").hidden = nets.length > 0;
  $("wifi-form").hidden = false;
  $("wifi-connect").hidden = true;
  face("Wi-Fi", nets.length ? "Pick a network" : "Type the network's name", null, "");
}

async function wifiAfterInstall(port) {
  face("Wi-Fi", "Waiting for the board to start", null, "");
  note($("wifi-result"), "Waiting for the board to start…");
  const st = port ? await wifiOpen(port, 30) : null;
  if (st === null) { note($("wifi-result"), "The board didn't answer. Unplug it, plug it in again, and click Connect for Wi-Fi.", "warn"); return; }
  await wifiShow(st);
}

$("wifi-connect").addEventListener("click", async () => {
  let port;
  try { port = await navigator.serial.requestPort({ filters: [{ usbVendorId: ESPRESSIF }] }); }
  catch { return; }                                           // (no board chosen)
  if (board) await letGo();
  note($("wifi-result"), "Connecting…");
  const st = await wifiOpen(port, 8);
  if (st === null) { note($("wifi-result"), "The board didn't answer Improv: it may run an older figOS. Update it first, or use bin/figos-board wifi.", "warn"); return; }
  await wifiShow(st);
});

$("wifi-ssid").addEventListener("change", () => { $("wifi-other-label").hidden = $("wifi-ssid").value !== ""; });

$("wifi-form").addEventListener("submit", async (ev) => {
  ev.preventDefault();
  const ssid = $("wifi-ssid").value || $("wifi-other").value.trim();
  const pass = $("wifi-pass").value;
  if (!ssid) { note($("wifi-result"), "Pick a network, or type its name.", "warn"); return; }
  if (pass && pass.length < 8) { note($("wifi-result"), "A Wi-Fi password has at least 8 characters.", "warn"); return; }
  $("wifi-join").disabled = true;
  note($("wifi-result"), `Joining ${ssid}…`);
  face("Joining", ssid, null, "");
  try {
    await provision({ ...wifi.dev, timeoutMs: 45000 }, ssid, pass);
    $("wifi-pass").value = "";
    face("On Wi-Fi", ssid, 1, "ok");
    note($("wifi-result"), `Joined ${ssid}. The board keeps it and joins it again after a restart.`, "good");
  } catch (e) {
    face("Not joined", ssid, null, "bad");
    note($("wifi-result"), `Not joined: ${e.message}.`, "warn");
  } finally {
    $("wifi-join").disabled = false;
  }
});

for (const el of document.querySelectorAll(".mode")) {
  el.querySelector("button").addEventListener("click", () => install(el.dataset.mode));
}

if (!navigator.serial) $("browser").hidden = false;
else on("s-wifi", true);                     // (a board that already runs figOS can take Wi-Fi without an install)
loadFromSite();

// The web flasher's decisions, with no browser in them (tested by test/plan.test.mjs): is a manifest sound, what is on
// the board, which installs are open to it, and what each writes.

// A flash size can rule out a board. It can't distinguish two builds with the same partition layout.
const BOARDS = {
  "waveshare-amoled-1.75c": { mb: 32, name: "Waveshare ESP32-S3-Touch-AMOLED-1.75C" },
  "crowpanel-1.28": { mb: 16, name: "Elecrow CrowPanel 1.28" },
  "m5stack-stopwatch": { mb: 16, name: "M5Stack StopWatch" },
};
export const boardName = (m) => BOARDS[m.board.id].name;
const forSize = (mb) => Object.values(BOARDS).filter((b) => b.mb === mb);

const sameLayout = (a, b) => a.length === b.length && a.every((p, i) => p.label === b[i].label && p.offset === b[i].offset && p.size === b[i].size);

const SHA = /^[0-9a-f]{64}$/, MD5 = /^[0-9a-f]{32}$/;
// a file name in the release folder: no folders, and not "." or ".." (which a URL reads as a folder)
const PATH = /^[A-Za-z0-9_-][A-Za-z0-9._-]*$/;
// the flash erases in 4 KB sectors: an image that shares a sector with another erases part of it when written
const SECTOR = 0x1000, MB = 0x100000;
// where the ROM looks for the bootloader, and where it looks for the partition table (CONFIG_PARTITION_TABLE_OFFSET)
const BOOTLOADER = 0, TABLE_AT = 0x8000;
// what an update replaces; every other partition it keeps (tools/board/make-release.py REPLACED_ON_UPDATE)
const REPLACED_ON_UPDATE = ["otadata", "ota_0", "ota_1"];
const int = (n) => Number.isSafeInteger(n) && n >= 0;
const sectorEnd = (i) => Math.ceil((i.offset + i.padded_size) / SECTOR) * SECTOR;

export function manifestProblems(m) {
  const bad = [];
  if (!m || m.schema !== 1) return ["this is not a figOS release manifest (schema 1)"];
  if (m.product !== "figOS" || !m.version) bad.push("no product or version");
  if (m.board?.chip !== "ESP32-S3" || !Object.hasOwn(BOARDS, m.board?.id) || BOARDS[m.board.id].mb !== m.board.flash_mb)
    bad.push("no supported board (check its id, chip and flash size)");
  if (!Array.isArray(m.images) || !m.images.length) return [...bad, "no images"];
  if (!Array.isArray(m.partitions) || !Array.isArray(m.kept_on_update)) return [...bad, "no partition table"];
  // each image on its own first: the checks between images below rely on these
  m.images.forEach((i, k) => {
    const who = `image ${k + 1}`;
    if (!i || typeof i !== "object") { bad.push(`${who} isn't a record`); return; }
    if (typeof i.name !== "string" || !i.name) bad.push(`${who} has no name`);
    if (typeof i.path !== "string" || !PATH.test(i.path)) bad.push(`${who}'s path isn't a file name in the release`);
    if (!SHA.test(i.sha256 ?? "") || !MD5.test(i.md5 ?? "")) bad.push(`${who} lacks its SHA-256 or MD5`);
    if (!int(i.size) || !i.size) bad.push(`${who} has no size`);
    // the read-back checks exactly what was written: the image padded to 4 bytes, as the loader writes it
    else if (i.padded_size !== i.size + (-i.size % 4 + 4) % 4) bad.push(`${who}'s padded size isn't its size padded to 4 bytes`);
    if (!int(i.offset)) bad.push(`${who} has no offset`);
    else if (i.offset % SECTOR) bad.push(`${who} doesn't start on a 4 KB sector`);
  });
  m.partitions.forEach((p, k) => {
    if (!p || typeof p.label !== "string" || !int(p.offset) || !int(p.size)) bad.push(`partition ${k + 1} lacks its label, offset or size`);
  });
  if (bad.length) return bad;
  const paths = m.images.map((i) => i.path);
  if (new Set(paths).size !== paths.length) bad.push("two images have the same file");
  const flash = m.board.flash_mb * MB;
  const sorted = [...m.images].sort((a, b) => a.offset - b.offset);
  sorted.forEach((i, k) => {
    if (sectorEnd(i) > flash) bad.push(`${i.name} runs past the board's ${m.board.flash_mb} MB of flash`);
    // each image starts on a sector (above), so images whose bytes don't meet never share a sector either
    if (k && i.offset < sorted[k - 1].offset + sorted[k - 1].padded_size) bad.push(`${i.name} overlaps ${sorted[k - 1].name}`);
  });
  if (!m.images.some((i) => i.offset === BOOTLOADER)) bad.push("no bootloader at 0x0");
  if (!m.images.some((i) => i.offset === TABLE_AT)) bad.push("no partition table at 0x8000");
  // the keep list is what an update promises: every partition but the firmware slots, and nothing that isn't there
  const labels = m.partitions.map((p) => p?.label);
  for (const label of labels)
    if (!REPLACED_ON_UPDATE.includes(label) && !m.kept_on_update.includes(label)) bad.push(`an update would overwrite ${label}`);
  for (const label of m.kept_on_update) if (!labels.includes(label)) bad.push(`the kept partition ${label} isn't in the table`);
  for (const i of m.images) for (const label of m.kept_on_update) {
    const p = m.partitions.find((x) => x.label === label);
    if (p && i.offset < p.offset + p.size && p.offset < sectorEnd(i)) bad.push(`${i.name} overlaps ${label}, which an update keeps`);
  }
  return bad;
}

// ESP-IDF custom descriptor after the image, segment and app headers (core/hwinfo.c).
const MODEL_AT = 0x120, MODEL_SIZE = 32;
function boardTag(bytes) {
  const tag = new TextDecoder().decode(bytes).replace(/\0+$/, "");
  return tag.startsWith("figOS:") ? tag.slice(6) : null;
}

export async function installedBoard(table, flashMb, read) {
  const app = table.find((p) => p.label === "ota_0");
  if (!app || !table.some((p) => p.label === "figstore") || forSize(flashMb).length === 1) return null;
  const bytes = await read(app.offset + MODEL_AT, MODEL_SIZE);
  if (bytes.length !== MODEL_SIZE) throw new Error("Incomplete firmware model");
  return boardTag(bytes);
}

/** Check the release's partition table and any firmware model tag against its manifest. */
export function releaseProblems(m, files) {
  const at = m.images.find((i) => i.offset === TABLE_AT);
  const written = parseTable(files.get(at.path));
  if (!sameLayout(written, m.partitions)) return ["the partition table in the release isn't the one its manifest describes"];
  const app = written.find((p) => p.label === "ota_0");
  const image = files.get(m.images.find((i) => i.offset === app?.offset)?.path);
  const id = image ? boardTag(image.subarray(MODEL_AT, MODEL_AT + MODEL_SIZE)) : null;
  return id !== null && id !== m.board.id ? ["the firmware model differs from its manifest"] : [];
}

export function parseTable(bytes) {
  const out = [], v = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  for (let i = 0; i + 32 <= bytes.length; i += 32) {
    if (bytes[i] !== 0xaa || bytes[i + 1] !== 0x50) break;
    const name = bytes.subarray(i + 12, i + 28), end = name.indexOf(0);
    out.push({
      label: new TextDecoder().decode(end < 0 ? name : name.subarray(0, end)), offset: v.getUint32(i + 4, true), size: v.getUint32(i + 8, true),
    });
  }
  return out;
}

/** What's on the board, and which of the three installs it can have. flashMb null: the chip didn't say. */
export function assess(m, { chip, flashMb, table, installed }) {
  if (!/ESP32-S3/i.test(chip ?? "")) return { state: "wrong-chip", refuse: `This is ${chip || "an unknown chip"}, not an ESP32-S3. Nothing was written.` };
  if (flashMb !== null && flashMb < m.board.flash_mb)
    return { state: "small-flash", refuse: `figOS needs ${m.board.flash_mb} MB of flash; this board has ${flashMb} MB. Nothing was written.` };
  // a bigger chip that is another supported board's: the firmware would boot and drive pins that board doesn't have
  const there = forSize(flashMb).map((b) => b.name).join(" or "), built = boardName(m);
  if (flashMb !== null && flashMb > m.board.flash_mb && there && built && there !== built)
    return { state: "other-board", refuse: `This release is for the ${built}, and this board, with ${flashMb} MB of flash, is the ${there}. Use the ${there}'s release. Nothing was written.` };
  if (installed != null && installed !== m.board.id)
    return { state: "other-board", refuse: `The installed firmware is for a different board than the ${built}. Check the model or see docs/recovery.md. Nothing was written.` };
  const figos = table.some((p) => p.label === "figstore");
  const same = figos && sameLayout(table, m.partitions);
  const state = same ? "figos" : figos ? "figos-old-layout" : "other";
  const off = (why) => ({ open: false, why });
  // an unknown flash size can't tell which board this is: nothing that erases the whole chip is offered
  const unknown = flashMb === null ? off("The board didn't say its flash size, so it can't be told which board it is. Unplug it, plug it in again and connect again.") : null;
  return {
    state,
    confirmBoard: forSize(m.board.flash_mb).length > 1,
    install: unknown ?? (figos ? off("figOS is already on this board. Update it, or erase it first.") : { open: true }),
    update: same ? { open: true }
      : figos ? off("This board has an older partition layout. Move it with bin/figos-board migrate, which keeps its data.")
      : off("figOS isn't on this board yet."),
    factory: unknown ?? { open: true },
  };
}

/** What a mode writes. Every mode writes the partition images and never the merged one, which would cover the settings. */
export function planFor(mode, m) {
  if (!["install", "update", "factory"].includes(mode)) throw new Error(`no mode ${mode}`);
  return { eraseAll: mode !== "update", images: [...m.images].sort((a, b) => a.offset - b.offset) };
}

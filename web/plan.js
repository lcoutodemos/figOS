// The web flasher's decisions, with no browser in them (tested by test/plan.test.mjs): is a manifest sound, what is on
// the board, which installs are open to it, and what each writes.

const SHA = /^[0-9a-f]{64}$/, MD5 = /^[0-9a-f]{32}$/;

export function manifestProblems(m) {
  const bad = [];
  if (!m || m.schema !== 1) return ["this is not a figOS release manifest (schema 1)"];
  if (m.product !== "figOS" || !m.version) bad.push("no product or version");
  if (m.board?.chip !== "ESP32-S3" || !(m.board?.flash_mb > 0)) bad.push("no board chip or flash size");
  if (!Array.isArray(m.images) || !m.images.length) return [...bad, "no images"];
  if (!Array.isArray(m.partitions) || !Array.isArray(m.kept_on_update)) return [...bad, "no partition table"];
  for (const i of m.images) {
    if (!/^[A-Za-z0-9._-]+$/.test(i.path ?? "")) bad.push(`image path ${i.path}`);
    if (!SHA.test(i.sha256 ?? "") || !MD5.test(i.md5 ?? "") || !(i.size > 0) || !Number.isInteger(i.offset) || i.offset < 0) bad.push(`image ${i.name} lacks its hashes or offset`);
  }
  const sorted = [...m.images].sort((a, b) => a.offset - b.offset);
  for (let k = 1; k < sorted.length; k++)
    if (sorted[k].offset < sorted[k - 1].offset + sorted[k - 1].size) bad.push(`${sorted[k].name} overlaps ${sorted[k - 1].name}`);
  for (const i of m.images) for (const label of m.kept_on_update) {
    const p = m.partitions.find((x) => x.label === label);
    if (p && i.offset < p.offset + p.size && p.offset < i.offset + i.size) bad.push(`${i.name} overlaps ${label}, which an update keeps`);
  }
  return bad;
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

// figOS's supported boards, told apart by their flash size (tools/figos/profiles; tools/board/boards.py flash_refusal)
const BOARDS = { 16: "Elecrow CrowPanel 1.28", 32: "Waveshare ESP32-S3-Touch-AMOLED-1.75C" };

const sameLayout = (a, b) => a.length === b.length && a.every((p, i) => p.label === b[i].label && p.offset === b[i].offset && p.size === b[i].size);

/** What's on the board, and which of the three installs it can have. flashMb null: the chip didn't say. */
export function assess(m, { chip, flashMb, table }) {
  if (!/ESP32-S3/i.test(chip ?? "")) return { state: "wrong-chip", refuse: `This is ${chip || "an unknown chip"}, not an ESP32-S3. Nothing was written.` };
  if (flashMb !== null && flashMb < m.board.flash_mb)
    return { state: "small-flash", refuse: `figOS needs ${m.board.flash_mb} MB of flash; this board has ${flashMb} MB. Nothing was written.` };
  // a bigger chip that is another supported board's: the firmware would boot and drive pins that board doesn't have
  const there = BOARDS[flashMb], built = BOARDS[m.board.flash_mb];
  if (flashMb !== null && flashMb > m.board.flash_mb && there && built && there !== built)
    return { state: "other-board", refuse: `This release is for the ${built}, and this board, with ${flashMb} MB of flash, is the ${there}. Use the ${there}'s release. Nothing was written.` };
  const figos = table.some((p) => p.label === "figstore");
  const same = figos && sameLayout(table, m.partitions);
  const state = same ? "figos" : figos ? "figos-old-layout" : "other";
  const off = (why) => ({ open: false, why });
  // an unknown flash size can't tell which board this is: nothing that erases the whole chip is offered
  const unknown = flashMb === null ? off("The board didn't say its flash size, so it can't be told which board it is. Unplug it, plug it in again and connect again.") : null;
  return {
    state,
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

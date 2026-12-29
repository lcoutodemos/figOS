import test from "node:test";
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { manifestProblems, releaseProblems, parseTable, installedBoard, assess, planFor } from "../plan.js";

const sha = "a".repeat(64), md5 = "b".repeat(32);
const partitions = [
  { label: "nvs", offset: 0x9000, size: 0x6000 }, { label: "otadata", offset: 0xf000, size: 0x2000 },
  { label: "ota_0", offset: 0x20000, size: 0x600000 }, { label: "figstore", offset: 0x1e00000, size: 0x200000 },
];
const image = (name, offset, size) => ({ name, path: `${name}.bin`, offset, size, padded_size: size + ((4 - size % 4) % 4), sha256: sha, md5 });
const manifest = (o = {}) => ({
  schema: 1, product: "figOS", version: "0.1.0", board: { id: "waveshare-amoled-1.75c", chip: "ESP32-S3", flash_mb: 32 }, partitions, kept_on_update: ["nvs", "figstore"],
  images: [image("firmware", 0x20000, 1000), image("bootloader", 0, 100), image("partition-table", 0x8000, 3072), image("otadata", 0xf000, 0x2000)], ...o,
});
const table = (parts) => {
  const b = new Uint8Array(32 * parts.length + 32).fill(0xff), v = new DataView(b.buffer);
  parts.forEach((p, i) => {
    b.set([0xaa, 0x50], i * 32); v.setUint32(i * 32 + 4, p.offset, true); v.setUint32(i * 32 + 8, p.size, true);
    b.fill(0, i * 32 + 12, i * 32 + 28); b.set(new TextEncoder().encode(p.label), i * 32 + 12);
  });
  return b;
};

test("a sound manifest", () => assert.deepEqual(manifestProblems(manifest()), []));
test("a bad manifest is named", () => {
  assert.ok(manifestProblems({ schema: 2 }).length);
  assert.ok(manifestProblems(null).length);
  assert.match(manifestProblems(manifest({ images: [...manifest().images, image("x", 0x9000, 16)] })).join(), /x overlaps nvs/);
  assert.match(manifestProblems(manifest({ images: [{ ...image("x", 0, 16), path: "../evil.bin" }] })).join(), /path/);
  assert.match(manifestProblems(manifest({ images: [{ ...image("x", 0, 16), sha256: "" }] })).join(), /SHA-256/);
  assert.ok(manifestProblems(manifest({ images: [image("x", -0x10000, 16)] })).length);
  assert.match(manifestProblems(manifest({ images: [...manifest().images.filter((i) => i.offset !== 0x20000), image("a", 0x20000, 0x2000), image("b", 0x21000, 1000)] })).join(), /b overlaps a/);
});

// both boards' releases as tools/board/make-release.py writes them, from real builds
const real = ["waveshare-amoled-1.75c", "crowpanel-1.28"].map((b) => JSON.parse(readFileSync(new URL(`fixtures/${b}.json`, import.meta.url))));
test("both boards' real releases are sound", () => { for (const m of real) assert.deepEqual(manifestProblems(m), [], m.board.id); });

const base = manifest().images;
const problems = (o) => manifestProblems(manifest(o)).join("; ");
test("each image is checked on its own, without throwing", () => {
  assert.match(problems({ images: [...base, null] }), /image 5 isn't a record/);
  assert.match(problems({ images: [...base, { ...image("x", 0x30000, 16), size: "16" }] }), /has no size/);
  assert.match(problems({ images: [...base, { ...image("x", 0x30000, 16), name: { toString() { throw new Error("no"); } } }] }), /has no name/);
  assert.match(problems({ images: [...base, { ...image("x", 0x30000, 16), offset: 196608.5 }] }), /no offset/);
  assert.match(problems({ images: [...base, { ...image("x", 0x30000, 16), offset: 2 ** 53 }] }), /no offset/);
  for (const path of [".", "..", ".hidden", "a/b", ""]) assert.match(problems({ images: [...base, { ...image("x", 0x30000, 16), path }] }), /path/, path);
  assert.match(problems({ partitions: [...partitions, null] }), /partition 5 lacks/);
});
test("the read-back covers the whole image", () => {
  assert.match(problems({ images: [...base, { ...image("x", 0x30000, 1001), padded_size: 1000 }] }), /padded size/);
  assert.match(problems({ images: [...base, { ...image("x", 0x30000, 1001), padded_size: undefined }] }), /padded size/);
  assert.equal(problems({ images: [...base, image("x", 0x30000, 1001)] }), "");
});
test("an image starts on a sector and fits the board's flash", () => {
  assert.match(problems({ images: [...base, image("x", 0x30010, 16)] }), /4 KB sector/);
  assert.match(problems({ images: [...base, image("x", 32 * 0x100000, 16)] }), /runs past the board's 32 MB/);
  assert.match(problems({ images: [...base, image("x", 32 * 0x100000 - 0x1000, 0x1001)] }), /runs past/);
  assert.equal(problems({ images: [...base, image("x", 0x1e00000 - 0x1000, 0x1000)] }), "");
  assert.match(problems({ board: { chip: "ESP32-S3", flash_mb: 8 } }), /no supported board/);
});
test("a release has its bootloader and partition table, each file once", () => {
  assert.match(problems({ images: base.filter((i) => i.offset !== 0) }), /no bootloader/);
  assert.match(problems({ images: base.filter((i) => i.offset !== 0x8000) }), /no partition table/);
  assert.match(problems({ images: [...base, { ...image("x", 0x30000, 16), path: "firmware.bin" }] }), /same file/);
});
test("the keep list keeps every partition but the firmware slots", () => {
  assert.match(problems({ kept_on_update: ["figstore"] }), /an update would overwrite nvs/);
  assert.match(problems({ kept_on_update: ["nvs", "figstore", "gone"] }), /gone isn't in the table/);
  // an image in a sector that a kept partition starts in is refused, though the bytes don't meet
  assert.match(problems({ partitions: [...partitions.slice(0, 3), { label: "figstore", offset: 0x20800, size: 0x1000 }],
    images: base }), /firmware overlaps figstore/);
});

// every layout of three images on a small flash, against a simulation of what writing them does to the flash
test("images never erase each other: every layout of three on a small flash", () => {
  const SECTOR = 0x1000, offsets = [0, 0x800, 0x1000, 0x2000, 0x3000], sizes = [1, 4, 0x7ff, 0x1000, 0x1001, 0x2000];
  let n = 0;
  for (const o1 of offsets) for (const s1 of sizes) for (const o2 of offsets) for (const s2 of sizes) for (const o3 of offsets) for (const s3 of sizes) {
    const ims = [[o1, s1], [o2, s2], [o3, s3]].map(([o, s], k) => image(`i${k}`, o, s));
    // the expected outcome, written apart from plan.js: write each image in turn the way the loader does (erase the
    // sectors it touches, write it padded to 4 bytes) and see whether an image written before loses a byte; and the
    // installer's rule that each image starts on a sector of its own
    const owner = new Map();
    let clobbered = false;
    for (const [k, i] of [...ims].sort((a, b) => a.offset - b.offset).entries()) {
      const end = i.offset + i.padded_size;
      for (let s = Math.floor(i.offset / SECTOR) * SECTOR; s < end; s += SECTOR) {
        for (let b = s; b < s + SECTOR; b++) if (owner.has(b) && owner.get(b) !== k) clobbered = true;
      }
      for (let b = i.offset; b < end; b++) owner.set(b, k);
    }
    const expected = !clobbered && ims.every((i) => i.offset % SECTOR === 0);
    const m = { schema: 1, product: "figOS", version: "x", board: { id: "crowpanel-1.28", chip: "ESP32-S3", flash_mb: 16 }, partitions: [], kept_on_update: [], images: ims };
    const got = !manifestProblems(m).some((p) => /overlaps|sector/.test(p));
    assert.equal(got, expected, JSON.stringify(ims.map((i) => [i.offset, i.size])));
    n++;
  }
  assert.equal(n, (offsets.length * sizes.length) ** 3);
});

test("the partition table a release writes is the one its manifest describes", () => {
  const m = manifest(), files = new Map([["partition-table.bin", table(partitions)]]);
  assert.deepEqual(releaseProblems(m, files), []);
  const moved = partitions.map((p) => (p.label === "nvs" ? { ...p, size: 0x5000 } : p));
  assert.match(releaseProblems(m, new Map([["partition-table.bin", table(moved)]])).join(), /isn't the one/);
  assert.match(releaseProblems(m, new Map([["partition-table.bin", table(partitions.slice(1))]])).join(), /isn't the one/);
});
test("the table on a board reads back", () => assert.deepEqual(parseTable(table(partitions)), partitions));
test("a blank table is empty", () => assert.deepEqual(parseTable(new Uint8Array(64).fill(0xff)), []));

const board = (o = {}) => ({ chip: "ESP32-S3 (QFN56)", flashMb: 32, table: [], ...o });
test("a wrong chip and a small flash are refused", () => {
  assert.equal(assess(manifest(), board({ chip: "ESP32-C3" })).state, "wrong-chip");
  const small = assess(manifest(), board({ flashMb: 16 }));
  assert.equal(small.state, "small-flash");
  assert.match(small.refuse, /needs 32 MB.*has 16 MB/);
  assert.equal(small.install, undefined);
});
test("an unknown flash size offers nothing that erases the chip", () => {
  const a = assess(manifest(), board({ flashMb: null }));
  assert.equal(a.state, "other");
  assert.ok(!a.install.open && !a.factory.open);
  assert.ok(assess(manifest(), board({ flashMb: null, table: partitions })).update.open);
});
test("another supported board's release is refused", () => {
  const crow = manifest({ board: { id: "crowpanel-1.28", chip: "ESP32-S3", flash_mb: 16 } });
  const a = assess(crow, board({ flashMb: 32 }));
  assert.equal(a.state, "other-board");
  assert.match(a.refuse, /CrowPanel.*Waveshare/);
  assert.equal(assess(manifest(), board({ flashMb: 16 })).state, "small-flash");
  assert.equal(assess(crow, board({ flashMb: 16 })).state, "other");
});
test("a new board: install, no update", () => {
  const a = assess(manifest(), board());
  assert.ok(a.install.open && a.factory.open && !a.update.open);
});
test("figOS on the same layout: update, not install", () => {
  const a = assess(manifest(), board({ table: partitions }));
  assert.ok(a.update.open && !a.install.open && a.factory.open);
});
test("figOS on another layout: migrate, no update", () => {
  const a = assess(manifest(), board({ table: partitions.slice(1) }));
  assert.equal(a.state, "figos-old-layout");
  assert.ok(!a.update.open && !a.install.open);
  assert.match(a.update.why, /migrate/);
});
test("what each mode writes", () => {
  const m = manifest({ merged: { path: "merged.bin", offset: 0 } });
  assert.equal(planFor("update", m).eraseAll, false);
  assert.equal(planFor("install", m).eraseAll, true);
  assert.equal(planFor("factory", m).eraseAll, true);
  assert.deepEqual(planFor("update", m).images.map((i) => i.offset), [0, 0x8000, 0xf000, 0x20000]);
  assert.ok(!planFor("update", m).images.some((i) => i.path === "merged.bin"));
  assert.throws(() => planFor("other", m));
});

test("two 16 MB boards require model confirmation for installs and updates", () => {
  for (const id of ["crowpanel-1.28", "m5stack-stopwatch"]) {
    const m = { ...real[1], board: { ...real[1].board, id } };
    assert.deepEqual(manifestProblems(m), []);
    const blank = assess(m, board({ flashMb: 16 }));
    assert.ok(blank.install.open && blank.factory.open && blank.confirmBoard);
    const installed = assess(m, board({ flashMb: 16, table: m.partitions }));
    assert.ok(installed.update.open && installed.confirmBoard);
    assert.equal(assess(m, board({ flashMb: 32 })).state, "other-board");
  }
  assert.equal(assess(manifest(), board()).confirmBoard, false);
  for (const id of [undefined, "unknown", "waveshare-amoled-1.75c"])
    assert.match(problems({ board: { id, chip: "ESP32-S3", flash_mb: 16 } }), /no supported board/);
});

test("the installed model and the release image must agree with the selected board", async () => {
  const m = real[1], app = m.images.find((i) => i.offset === 0x20000);
  const image = new Uint8Array(0x140), read = (at, n) => image.slice(at - app.offset, at - app.offset + n);
  const files = new Map([["partition-table.bin", table(m.partitions)], [app.path, image]]);
  assert.equal(await installedBoard(m.partitions, 16, read), null);
  await assert.rejects(installedBoard(m.partitions, 16, () => new Uint8Array(1)));
  for (const id of ["crowpanel-1.28", "m5stack-stopwatch"]) {
    image.fill(0).set(new TextEncoder().encode("figOS:" + id), 0x120);
    const installed = await installedBoard(m.partitions, 16, read);
    assert.equal(installed, id);
    assert.equal(releaseProblems(m, files).length, id === m.board.id ? 0 : 1);
    const device = board({ flashMb: 16, table: m.partitions, installed });
    for (const target of ["crowpanel-1.28", "m5stack-stopwatch"]) {
      const report = assess({ ...m, board: { ...m.board, id: target } }, device);
      assert.equal(report.state, id === target ? "figos" : "other-board");
    }
  }
});

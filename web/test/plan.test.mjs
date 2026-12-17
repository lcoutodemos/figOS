import test from "node:test";
import assert from "node:assert/strict";
import { manifestProblems, parseTable, assess, planFor } from "../plan.js";

const sha = "a".repeat(64), md5 = "b".repeat(32);
const partitions = [
  { label: "nvs", offset: 0x9000, size: 0x6000 }, { label: "otadata", offset: 0xf000, size: 0x2000 },
  { label: "ota_0", offset: 0x20000, size: 0x600000 }, { label: "figstore", offset: 0x1e00000, size: 0x200000 },
];
const image = (name, offset, size) => ({ name, path: `${name}.bin`, offset, size, sha256: sha, md5 });
const manifest = (o = {}) => ({
  schema: 1, product: "figOS", version: "0.1.0", board: { chip: "ESP32-S3", flash_mb: 32 }, partitions, kept_on_update: ["nvs", "figstore"],
  images: [image("firmware", 0x20000, 1000), image("bootloader", 0, 100), image("otadata", 0xf000, 0x2000)], ...o,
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
  assert.match(manifestProblems(manifest({ images: [image("x", 0x9000, 16)] }))[0], /overlaps nvs/);
  assert.match(manifestProblems(manifest({ images: [{ ...image("x", 0, 16), path: "../evil.bin" }] })).join(), /path/);
  assert.match(manifestProblems(manifest({ images: [{ ...image("x", 0, 16), sha256: "" }] })).join(), /hashes/);
  assert.ok(manifestProblems(manifest({ images: [image("x", -0x10000, 16)] })).length);
  assert.match(manifestProblems(manifest({ images: [image("a", 0x20000, 1000), image("b", 0x20010, 1000)] })).join(), /b overlaps a/);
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
  const crow = manifest({ board: { chip: "ESP32-S3", flash_mb: 16 } });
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
  assert.deepEqual(planFor("update", m).images.map((i) => i.offset), [0, 0xf000, 0x20000]);
  assert.ok(!planFor("update", m).images.some((i) => i.path === "merged.bin"));
  assert.throws(() => planFor("other", m));
});

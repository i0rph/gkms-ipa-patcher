import assert from "node:assert/strict";
import { test } from "node:test";
import { openAsBlob } from "node:fs";
import { PACK_FILES, readPack } from "../js/pack.js";
import { assertConvertible, BUNDLE_ID, inspect } from "../js/patch.js";
import { parsePlist, serializePlist } from "../js/plist.js";
import { crc32, parseZip, readEntry, ZipBuilder } from "../js/zip.js";

const enc = new TextEncoder(), dec = new TextDecoder();

test("Info.plist: XML의 값과 순서를 보존한다", () => {
  const xml = `<?xml version="1.0" encoding="UTF-8"?><!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict><key>A &amp; B</key><string>学マス &lt;1&gt;</string><!-- 주석 --><key>n</key><integer>42</integer><key>e</key><array/>
<key>l</key><array><true/><false/><dict><key>d</key><data>AQID</data></dict></array><key>s</key><string></string></dict></plist>`;
  const p = parsePlist(enc.encode(xml));
  assert.deepEqual([...p.keys()], ["A & B", "n", "e", "l", "s"]);
  assert.equal(p.get("A & B"), "学マス <1>");
  assert.deepEqual(p.get("l"), [true, false, new Map([["d", { tag: "data", text: "AQID" }]])]);
  assert.deepEqual(parsePlist(serializePlist(p)), p);
});

test("Info.plist: 바이너리 형식을 읽는다", () => {
  // {"name": "학마스", "on": true, "n": 300, "list": ["a"]} (plutil -convert binary1)
  const bin = Buffer.from("YnBsaXN0MDDUAQIDBAUGCAlRblRsaXN0VG5hbWVSb24RASyhB1FhY9VZucjCpAkIERMYHSAjJScuAAAAAAAAAQEAAAAAAAAACgAAAAAAAAAAAAAAAAAAAC8=", "base64");
  assert.deepEqual(new Map([...parsePlist(new Uint8Array(bin))].sort()), new Map([
    ["list", ["a"]], ["n", { tag: "integer", text: "300" }], ["name", "학마스"], ["on", true]]));
});

test("ZIP: 추가·복사한 항목을 그대로 읽고 권한을 채운다", async () => {
  const big = new Uint8Array(3_000_000).map((_, i) => i % 7), a = new ZipBuilder();
  await a.add("x/압축.bin", [big.subarray(0, 1_234_567), big.subarray(1_234_567)], 0o100755, { compress: true });
  await a.add("x/raw", enc.encode("hello"), 0);
  const first = a.finish(), list = await parseZip(first), b = new ZipBuilder();
  for (const e of list) b.copy(first, e, 0o100644);
  assert.throws(() => b.copy(first, list[0], 0), /중복/);
  const out = b.finish(), [p, q] = await parseZip(out);
  assert.equal(p.method, 8);
  assert.ok(Buffer.from(await readEntry(out, p)).equals(Buffer.from(big)));
  assert.equal(dec.decode(await readEntry(out, q)), "hello");
  assert.deepEqual([p.extAttr >>> 16, q.extAttr >>> 16], [0o100755, 0o100644]);
  assert.equal(crc32(enc.encode("123456789")), 0xcbf43926);
});

test("IPA가 아닌 ZIP은 이유를 알려 준다", async () => {
  const z = new ZipBuilder();
  await z.add("a.txt", enc.encode("a"), 0o100644);
  await assert.rejects(inspect(z.finish()), /앱이 들어 있지 않은/);
  await assert.rejects(inspect(new Blob(["not a zip"])), /IPA 파일이 아닙니다/);
});

test("다른 앱과 암호화된 IPA는 받지 않는다", () => {
  const game = { kind: "game", bundleId: BUNDLE_ID, encrypted: [] };
  assertConvertible(game);
  assertConvertible({ ...game, encrypted: ["PlugIns/a.appex/a"] });
  assert.throws(() => assertConvertible({ ...game, bundleId: "other.id" }), /다른 앱.*other\.id/);
  assert.throws(() => assertConvertible({ ...game, encrypted: ["game"] }), /암호화/);
});

test("페이지에 넣은 Localify 패치 파일을 읽는다", async () => {
  const pack = await readPack(await openAsBlob(new URL("../localify/pack.zip", import.meta.url)));
  assert.match(pack.version, /^\d+\.\d+/);
  assert.ok(pack.methods.length);
  for (const f of PACK_FILES) assert.ok(pack.files[f].length, f);
});

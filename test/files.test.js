import assert from "node:assert/strict";
import { EXTRA_TARGETS, readyFeatures } from "../js/extras.js";
import { test } from "node:test";
import { openAsBlob } from "node:fs";
import { readFile } from "node:fs/promises";
import { PACK_FILES, readPack } from "../js/pack.js";
import { MachO } from "../js/macho.js";
import { assertConvertible, BUNDLE_ID, convert, inspect } from "../js/patch.js";
import { hookedIn, PATCH_URL, settingsPlist, TWEAK_TARGETS } from "../js/tweaks.js";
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
  await assert.rejects(inspect(new Blob(["not a zip"])), /IPA를 읽을 수 없습니다/);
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

/** 이미 한글패치된 것처럼 보이는 가장 작은 IPA */
async function patchedIpa() {
  const exe = new Uint8Array(0x1000), v = new DataView(exe.buffer), app = "Payload/g.app/";
  // SDK 26.0으로 빌드했다는 표시 하나만 있는 arm64 실행파일
  [0xfeedfacf, 0x0100000c, 0, 2, 1, 24, 0, 0, 0x32, 24, 2, 0x100000, 0x1a0000, 0].forEach((x, i) => v.setUint32(4 * i, x, true));
  const z = new ZipBuilder(), plist = new Map([["CFBundleExecutable", "g"], ["CFBundleIdentifier", BUNDLE_ID], ["CFBundleShortVersionString", "1.2.3"]]);
  await z.add(app + "Info.plist", serializePlist(plist), 0o100644);
  await z.add(app + "g", exe, 0o100755);
  await z.add(app + "Frameworks/GakumasLocalifyIOS_KR.dylib", enc.encode("plugin"), 0o100755);
  return { app, plist, exe, blob: z.finish() };
}

test("이미 패치된 IPA에는 설치 환경용 트윅 두 개를 한 번만 넣는다", async () => {
  let { app, blob } = await patchedIpa();
  for (const round of [1, 2]) {
    const r = await convert(blob, { loadPack: () => assert.fail("한글패치 파일이 필요 없는 IPA다") });
    assert.equal(r.version, "1.2.3");
    const list = await parseZip(blob = r.blob), read = async n => new Uint8Array(await readEntry(blob, list.find(e => e.name === app + n)));
    const main = new MachO(await read("g"));
    const [build, ...libs] = main.commands();
    assert.equal(main.v.getUint32(build.off + 16, true), 0x1b0100, "iPhone Duo 화면을 채우려면 SDK 27.1 표시가 필요하다");
    assert.deepEqual(libs.map(c => main.dylibName(c)), ["GKSceneFix", "GKMacFix"].map(n => `@executable_path/Frameworks/${n}.dylib`), `${round}번째`);
    for (const n of ["GKSceneFix", "GKMacFix"]) {
      assert.equal(list.filter(e => e.name === `${app}Frameworks/${n}.dylib`).length, 1);
      const lib = await read(`Frameworks/${n}.dylib`);
      assert.equal(new DataView(lib.buffer, lib.byteOffset).getUint32(12, true), 6, "dylib이어야 한다");
      new MachO(lib);
    }
    const info = parsePlist(await read("Info.plist"));
    assert.equal(info.get("CADisableMinimumFrameDurationOnPhone"), true);
    assert.equal(info.get("UIRequiresFullScreenIgnoredStartingWithVersion"), "27.0");
    assert.equal(info.get("UISupportedInterfaceOrientations~ipad").length, 4);
    assert.equal(info.has("CFBundleDisplayName"), false, "이미 패치된 IPA의 이름은 그대로 둔다");
    assert.equal(list.filter(e => e.name === app + "Settings.bundle/Root.plist").length, 1);
    assert.deepEqual(await read("Settings.bundle/Root.plist"), settingsPlist(), "게임 함수를 심지 않았으니 프레임과 화면 방향만 있어야 한다");
  }
});

test("추가 기능을 끄면 서명 앱용 수정만 넣는다", async () => {
  const { app, plist, exe, blob } = await patchedIpa();
  const opts = { extras: false, loadPack: () => assert.fail("한글패치 파일이 필요 없는 IPA다") };
  const { blob: out } = await convert(blob, opts), list = await parseZip(out), read = async n => new Uint8Array(await readEntry(out, list.find(e => e.name === app + n)));
  assert.deepEqual(list.map(e => e.name.slice(app.length)).sort(), ["Frameworks/GKSceneFix.dylib", "Frameworks/GakumasLocalifyIOS_KR.dylib", "Info.plist", "g"]);
  assert.deepEqual(parsePlist(await read("Info.plist")), plist, "화면 설정은 그대로 둔다");
  const main = new MachO(await read("g")), [build, ...libs] = main.commands();
  assert.equal(main.v.getUint32(build.off + 16, true), new DataView(exe.buffer).getUint32(48, true), "SDK 표시도 그대로 둔다");
  assert.deepEqual(libs.map(c => main.dylibName(c)), ["@executable_path/Frameworks/GKSceneFix.dylib"]);
  // 페이지가 안내를 고를 수 있게 무엇이 이미 들어 있는지 알려 준다
  const full = await convert(blob, { ...opts, extras: true }), state = async b => { const { hasFix, hasExtras } = await inspect(b); return [hasFix, hasExtras]; };
  assert.deepEqual([await state(blob), await state(out), await state(full.blob)], [[false, false], [true, false], [true, true]]);
  const logs = [], again = await convert(out, { ...opts, log: m => logs.push(m) });
  assert.ok(Buffer.from(await again.blob.arrayBuffer()).equals(Buffer.from(await out.arrayBuffer())), "더 넣을 것이 없으면 그대로여야 한다");
  assert.equal(logs.at(-1), "새로 추가한 파일은 없습니다.");
  // 이미 넣은 추가 기능은 뺄 수 없다
  await assert.rejects(convert(full.blob, opts), /추가 기능이 들어 있는/);
});

test("SDK 표시는 올리기만 한다", () => {
  const exe = new Uint8Array(0x100), v = new DataView(exe.buffer);
  [0xfeedfacf, 0x0100000c, 0, 2, 1, 24, 0, 0, 0x32, 24, 2, 0x100000, 0x1b0200, 0].forEach((x, i) => v.setUint32(4 * i, x, true));
  assert.equal(new MachO(exe).raiseSdk(27, 1), false);
  assert.equal(v.getUint32(48, true), 0x1b0200);
});

test("한글패치에 적힌 번역 주소가 설정의 기본 주소와 같다", async () => {
  const { files } = await readPack(await openAsBlob(new URL("../localify/pack.zip", import.meta.url)));
  assert.ok(Buffer.from(files["plugin.bin"]).includes(Buffer.from(PATCH_URL + "\0")));
});

test("설정 목록은 모두 게임 설정이 기본이고, 쓸 수 있는 기능만 나온다", async () => {
  const list = hooked => parsePlist(settingsPlist(hooked)).get("PreferenceSpecifiers"), items = hooked => list(hooked).filter(s => s.has("Key"));
  const keys = hooked => items(hooked).map(s => s.get("Key").replace("GKMacFix.", ""));
  const all = new Set(TWEAK_TARGETS.keys()), without = n => new Set([...all].filter(i => i !== n));
  const detail = ["renderScale", "volume", "reflection", "lod"];
  const patch = ["masterTrans", "patchUpdate", "patchURL", "textTest", "textExport"];
  assert.deepEqual(keys(), ["frameRate", "orientation", ...patch]);
  assert.deepEqual(keys(all), ["frameRate", "quality", ...detail, "orientation", "fullLive", "autoPhoto", /* "showSp", */ ...patch]);
  assert.deepEqual(keys(without(0)), ["frameRate", "orientation", "fullLive", "autoPhoto", /* "showSp", */ ...patch]);
  assert.deepEqual(keys(without(65)), ["frameRate", "quality", ...detail, "orientation", "fullLive", /* "showSp", */ ...patch]);
  assert.deepEqual(keys(without(22)), ["frameRate", "quality", ...detail, "orientation", "autoPhoto", /* "showSp", */ ...patch]);

  // 빈 묶음과 설명은 넣지 않는다
  for (const hooked of [new Set(), all, without(9)]) list(hooked).forEach((s, i, l) => {
    assert.ok(!s.has("FooterText"));
    if (!s.has("Key")) assert.ok(s.get("Title") && l[i + 1]?.has("Key"), "항목이 없는 묶음: " + s.get("Title"));
  });

  // 만든 IPA를 다시 패치해도 목록이 그대로다
  for (const hooked of [new Set(), all, without(0), without(65), without(22)]) assert.deepEqual(settingsPlist(hookedIn(new TextDecoder().decode(settingsPlist(hooked)))), settingsPlist(hooked));

  const source = (await Promise.all(["framerate.h", "tweaks.h", "fill.h", "translation.h"].map(f => readFile(new URL("../tools/macfix/" + f, import.meta.url), "utf8")))).join("");
  for (const item of items(all)) {
    assert.ok(source.includes(`@"${item.get("Key")}"`), "트윅이 읽는 키와 같아야 한다: " + item.get("Key"));
    if (item.get("Type") === "PSToggleSwitchSpecifier") { assert.equal(item.get("DefaultValue"), ["GKMacFix.masterTrans", "GKMacFix.patchUpdate"].includes(item.get("Key"))); continue; }
    if (item.get("Type") === "PSTextFieldSpecifier") { assert.equal(item.get("DefaultValue"), PATCH_URL); continue; }
    const values = item.get("Values").map(v => Number(v.text));
    assert.equal(item.get("Titles").length, values.length);
    assert.deepEqual([item.get("DefaultValue").text, values[0]], ["0", 0]);
  }
  assert.deepEqual(items()[0].get("Values").map(v => Number(v.text)), [0, 60, 120]);
  // 트윅은 한글패치에 적힌 주소와 똑같은 글자를 찾아 바꾼다
  assert.ok(source.includes(`kPatchAddress = @"${PATCH_URL}"`));
  // 번호가 js와 트윅 양쪽에서 같은 순서인지 개수로 확인한다
  assert.equal(source.match(/enum \{ (.+), kTweakCount \}/)[1].split(", ").length, TWEAK_TARGETS.length);
});

test("추가 기능은 함수가 모두 심어졌을 때만 설정에 나온다", async () => {
  const source = await readFile(new URL("../tools/extras/Extras.mm", import.meta.url), "utf8");
  const addrs = EXTRA_TARGETS.map((_, i) => 0x1000 + i * 16);
  const shown = features => parsePlist(settingsPlist(new Set(features))).get("PreferenceSpecifiers").filter(s => s.get("Key")?.startsWith("GKExtras.")).map(s => s.get("Key").slice(9));
  const all = readyFeatures(addrs, new Set(addrs));
  assert.deepEqual(shown(all).sort(), ["badges", "costumes", "freeCamera", "lives", "produceBgm"]);
  for (const key of shown(all)) assert.ok(source.includes(`on(@"${key}")`), "라이브러리가 읽는 키와 같아야 한다: " + key);
  const camera = EXTRA_TARGETS.findIndex(t => t.feature === "freeCamera");
  assert.ok(!shown(readyFeatures(addrs, new Set(addrs.filter((_, i) => i !== camera)))).includes("freeCamera"));
});

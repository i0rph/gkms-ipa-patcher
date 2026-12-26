// Localify IPA에서 패치에 필요한 파일만 꺼내 localify/pack.zip을 만든다. Localify가 업데이트되면 다시 실행한다.
// 사용법: node tools/make-pack.mjs <GakumasLocalify-x.y.z.ipa>
import { createHash } from "node:crypto";
import { openAsBlob } from "node:fs";
import { mkdir, writeFile } from "node:fs/promises";
import { MachO } from "../js/macho.js";
import { findPack, PACK_FILES } from "../js/pack.js";
import { BUNDLE_ID } from "../js/patch.js";
import { parsePlist } from "../js/plist.js";
import { parseZip, readEntry, ZipBuilder } from "../js/zip.js";

const check = (ok, why) => { if (!ok) { console.error(why); process.exit(1); } };
const [path] = process.argv.slice(2);
check(path, "사용법: node tools/make-pack.mjs <GakumasLocalify-x.y.z.ipa>");

const ipa = await openAsBlob(path), entries = await parseZip(ipa), app = findPack(entries);
check(app, "Localify IPA가 아닙니다. PatchPack 폴더가 없습니다.");
const read = async name => {
  const e = entries.find(e => e.name === `Payload/${app}/${name}`);
  check(e, "필요한 파일이 없습니다: " + name);
  return readEntry(ipa, e);
};
const profile = JSON.parse(new TextDecoder().decode(await read("PatchPack/profile.json")));
check(profile.schema === 3, `지원하지 않는 패치 형식입니다: schema ${profile.schema}`);
check(profile.bundleIdentifier === BUNDLE_ID, "대상 게임이 다릅니다: " + profile.bundleIdentifier);
check(profile.methods?.length && profile.methods.every(m => m.image && m.class && m.method && Array.isArray(m.parameters)), "후킹 목록 형식이 올바르지 않습니다.");

const files = {};
for (const f of PACK_FILES) files[f] = await read("PatchPack/" + f);
const text = f => new MachO(files[f]).section("__TEXT", "__text");
for (const [what, data, want] of [
  ["plugin.bin", text("plugin.bin"), profile.pluginTextSHA256], ["adapter.bin", text("adapter.bin"), profile.adapterTextSHA256],
  ["translation-seed.zip", files["translation-seed.zip"], profile.translationSeedSHA256],
]) check(createHash("sha256").update(data).digest("hex") === want, "체크섬이 맞지 않습니다: " + what);

const info = {
  version: parsePlist(await read("Info.plist")).get("CFBundleShortVersionString"), pluginVersion: profile.pluginVersion,
  methods: profile.methods.map(({ image, namespace, class: cls, method, parameters }) => ({ image, namespace, class: cls, method, parameters })),
};
const zip = new ZipBuilder();
await zip.add("pack.json", new TextEncoder().encode(JSON.stringify(info)), 0o100644, { compress: true });
for (const f of PACK_FILES) await zip.add(f, files[f], 0o100644, { compress: true });
const out = new URL("../localify/", import.meta.url), data = Buffer.from(await zip.finish().arrayBuffer());
await mkdir(out, { recursive: true });
await writeFile(new URL("pack.zip", out), data);
console.log(`localify/pack.zip: Localify ${info.version}, 플러그인 ${info.pluginVersion}, 메서드 ${info.methods.length}개, ${(data.length / 1048576).toFixed(1)} MB`);

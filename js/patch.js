// IPA 종류를 판별하고 패치된 IPA를 조립한다.
import { FULLSCREEN_LIVE_TARGETS, installHooks } from "./hooks.js";
import { resolveMethods } from "./il2cpp.js";
import { isEncrypted, isExecutable, isMachO64, MachO } from "./macho.js";
import { findPack } from "./pack.js";
import { parsePlist, serializePlist } from "./plist.js";
import { SCENEFIX_B64, SCENEFIX_NAME } from "./scenefix.js";
import { parseZip, readEntry, readEntryHead, ZipBuilder } from "./zip.js";

const PLUGIN_HINT = "GakumasLocalifyIOS", PLUGIN_NAME = PLUGIN_HINT + "_KR.dylib", ADAPTER_NAME = "GKStaticHooks.dylib";
const UNITY = "Frameworks/UnityFramework.framework/UnityFramework", METADATA = "Data/Managed/Metadata/global-metadata.dat";
export const BUNDLE_ID = "jp.co.bandainamcoent.BNEI0421";
const DISPLAY_NAME = "학원마스";
const MODE_EXEC = 0o100755, MODE_FILE = 0o100644;
const HEAD = 0x10000; // 로드 명령은 앞 64KB 안에 있다

function guessMode(rel, exeName) {
  if (rel.endsWith("/")) return 0o40755;
  if (rel === exeName || rel.endsWith(".dylib")) return MODE_EXEC;
  const m = rel.match(/(?:^|\/)([^/]+)\.(framework|appex)\/([^/]+)$/);
  return m && m[1] === m[3] ? MODE_EXEC : MODE_FILE;
}

/**
 * 파일을 풀지 않고 종류만 빠르게 확인한다.
 * kind: "patched"(이미 한글패치된 게임) | "game"(순정 게임)
 */
export async function inspect(file) {
  const entries = await parseZip(file);
  if (findPack(entries)) throw new Error("게임이 아니라 Localify IPA입니다. 게임 IPA를 선택하세요.");
  const apps = new Set(entries.map(e => e.name.match(/^Payload\/([^/]+\.app)\//)?.[1]).filter(Boolean));
  if (apps.size !== 1) throw new Error(apps.size ? "앱이 여러 개 들어 있는 IPA입니다. 게임만 들어 있는 IPA를 선택하세요." : "앱이 들어 있지 않은 파일입니다. 게임 IPA를 선택하세요.");
  const [app] = apps, prefix = `Payload/${app}/`;
  const byName = new Map(entries.map(e => [e.name, e]));
  const entry = rel => {
    const e = byName.get(prefix + rel);
    if (!e) throw new Error("IPA에 필요한 파일이 없습니다: " + rel);
    return e;
  };
  const info = parsePlist(await readEntry(file, entry("Info.plist")));
  const text = k => (typeof info.get(k) === "string" ? info.get(k) : "");
  const exeName = text("CFBundleExecutable");
  if (!exeName || exeName.includes("/")) throw new Error("메인 실행파일 이름을 읽을 수 없습니다.");
  const patched = entries.some(e => e.name.startsWith(prefix + "Frameworks/" + PLUGIN_HINT));

  const encrypted = [];
  for (const e of entries) {
    const rel = e.name.slice(prefix.length);
    if (!e.name.startsWith(prefix) || rel.endsWith("/") || guessMode(rel, exeName) !== MODE_EXEC) continue;
    const head = await readEntryHead(file, e, HEAD);
    if (isMachO64(head) && isEncrypted(head)) encrypted.push(rel);
  }
  return {
    kind: patched ? "patched" : "game", entries, app, prefix, entry, info, exeName, encrypted,
    bundleId: text("CFBundleIdentifier"), version: text("CFBundleShortVersionString") || text("CFBundleVersion"),
  };
}

/** 패치할 수 없는 IPA면 예외. 확장 기능(PlugIns)만 암호화가 남은 경우는 경고로 넘긴다. */
export function assertConvertible({ kind, bundleId, encrypted }) {
  if (kind === "game" && bundleId !== BUNDLE_ID) throw new Error(`학원 아이돌마스터가 아닌 다른 앱입니다(${bundleId}). 게임 IPA를 선택하세요.`);
  if (encrypted.some(r => !r.startsWith("PlugIns/")))
    throw new Error("App Store 암호화(FairPlay)가 걸려 있어 패치할 수 없습니다. 암호화되지 않은 IPA를 선택하세요.");
}

/** 플러그인이 후킹 실패를 성공으로 덮어쓰지 않게 하고, 어댑터를 먼저 불러오게 한다. */
function preparePlugin(raw) {
  const m = new MachO(raw.slice());
  const start = m.symbol("__ZN16IOSHookInstaller11InstallHookEPvS0_PS0_"), hits = [];
  for (let a = start; a < start + 0x100; a += 4) {
    const o = m.offset(a);
    // blr xN 바로 뒤의 mov x0, #0 → 어댑터가 돌려준 결과를 그대로 쓰도록 nop으로
    if ((m.v.getUint32(o, true) & 0xfffffc1f) >>> 0 === 0xd63f0000 && m.v.getUint32(o + 4, true) === 0xd2800000) hits.push(o + 4);
  }
  if (hits.length !== 1) throw new Error("이 Localify 버전의 플러그인 구조는 아직 지원하지 않습니다.");
  m.v.setUint32(hits[0], 0xd503201f, true);
  m.stripSignature();
  if (!m.loadLibrary("@loader_path/" + ADAPTER_NAME)) throw new Error("플러그인에 이미 어댑터가 연결되어 있습니다.");
  return m.u8;
}

function editedInfo(info) {
  const out = new Map(info);
  out.set("CFBundleDisplayName", DISPLAY_NAME);
  out.set("UIFileSharingEnabled", true);
  out.set("LSSupportsOpeningDocumentsInPlace", true);
  return serializePlist(out);
}

const b64ToBytes = b64 => Uint8Array.from(atob(b64), c => c.charCodeAt(0));

/**
 * 순정 게임이면 Localify 패치와 자체 서명 설치용 수정(GKSceneFix)을, 이미 패치된 IPA면 그 수정만 넣는다.
 * @param opts {loadPack, fullScreenLive, log} loadPack은 순정 게임일 때만 부른다.
 */
export async function convert(file, { loadPack, fullScreenLive = false, log = () => {} }) {
  log("IPA 확인 중…");
  const ipa = await inspect(file);
  const { prefix, entry, exeName, encrypted } = ipa, full = ipa.kind === "game";
  log(`앱: ${ipa.app} ${ipa.version} (항목 ${ipa.entries.length}개)`);
  assertConvertible(ipa);
  if (encrypted.length) log("경고: 암호화가 남은 확장 기능이 있습니다. 설치가 안 되면 서명할 때 제외하세요: " + encrypted.join(", "), "warn");

  const replaced = new Map(), added = new Map();
  let pack = null;
  if (full) {
    log("한글패치 파일 받는 중…");
    pack = await loadPack();
    log(`Localify ${pack.version} (플러그인 ${pack.pluginVersion}) 적용`);
    replaced.set(UNITY, { data: await patchUnity(file, entry, pack, fullScreenLive, log), mode: MODE_EXEC, compress: true });
    replaced.set("Info.plist", { data: editedInfo(ipa.info), mode: MODE_FILE, compress: true });
    added.set("Frameworks/" + PLUGIN_NAME, { data: preparePlugin(pack.files["plugin.bin"]), mode: MODE_EXEC, compress: true });
    added.set("Frameworks/" + ADAPTER_NAME, { data: pack.files["adapter.bin"], mode: MODE_EXEC, compress: true });
    for (const f of ["il2cpp.bin", "il2cpp_map.json", "translation-seed.zip"]) added.set("GKPatchData/" + f, { data: pack.files[f], mode: MODE_FILE, compress: true });
    // 첫 실행 때 플러그인이 이 게임 버전에 맞는 데이터를 새로 받게 하는 표시
    added.set("GKPatchData/gameVersion.txt", { data: new TextEncoder().encode("refresh-required"), mode: MODE_FILE });
  }

  const raw = await readEntry(file, entry(exeName));
  if (!isExecutable(raw)) throw new Error("메인 실행파일 형식이 올바르지 않습니다.");
  const exe = new MachO(raw);
  if (full) exe.stripSignature();
  const loads = [
    full && exe.loadLibrary("@executable_path/Frameworks/" + PLUGIN_NAME),
    exe.loadLibrary("@executable_path/Frameworks/" + SCENEFIX_NAME, n => n.includes(PLUGIN_HINT)),
  ];
  if (loads.some(Boolean)) replaced.set(exeName, { data: exe.u8, mode: MODE_EXEC });
  log(loads.some(Boolean) ? "메인 실행파일에 로드 명령 추가" : "이미 로드 명령이 있어 그대로 둡니다.");
  added.set("Frameworks/" + SCENEFIX_NAME, { data: b64ToBytes(SCENEFIX_B64), mode: MODE_EXEC });

  log("IPA 만드는 중…");
  const zip = new ZipBuilder();
  let fixed = 0;
  for (const e of ipa.entries) {
    const inApp = e.name.startsWith(prefix), rel = inApp ? e.name.slice(prefix.length) : "";
    if (inApp && added.has(rel)) continue;
    // 내용이 바뀌어 옛 서명은 무효다. 어차피 설치할 때 다시 서명한다.
    if (full && /\/_CodeSignature\/|\/embedded\.mobileprovision$/.test(e.name)) continue;
    if (!(e.extAttr >>> 16)) fixed++;
    const r = inApp && replaced.get(rel);
    if (!r) { zip.copy(file, e, guessMode(rel || e.name, exeName)); continue; }
    await zip.add(e.name, r.data, (e.extAttr >>> 16) || r.mode, { compress: r.compress, time: e.time, date: e.date });
    replaced.delete(rel);
    r.data = null;
  }
  if (replaced.size) throw new Error("IPA에 넣지 못한 파일이 있습니다: " + [...replaced.keys()].join(", "));
  for (const [rel, a] of added) await zip.add(prefix + rel, a.data, a.mode, { compress: a.compress });
  if (fixed) log(`권한 정보가 없던 항목 ${fixed}개 복구 (실행파일·dylib 0755)`);
  log("추가한 파일: " + [...added.keys()].join(", "));
  return { blob: zip.finish(), version: ipa.version, localify: pack?.version ?? null };
}

async function patchUnity(file, entry, pack, fullScreenLive, log) {
  log("게임 코드 읽는 중…");
  const unity = new MachO(await readEntry(file, entry(UNITY)));
  const metadata = await readEntry(file, entry(METADATA));
  const targets = fullScreenLive ? [...pack.methods, ...FULLSCREEN_LIVE_TARGETS] : pack.methods;
  const addrs = resolveMethods(unity, metadata, targets);
  log(`후킹할 메서드 ${pack.methods.length}개를 모두 찾았습니다.`);
  const { sites, aspects, parts } = installHooks(unity, addrs.slice(0, pack.methods.length), { aspectTargets: addrs.slice(pack.methods.length) });
  log(`후킹 코드 ${sites.length}개 삽입` + (aspects.length ? `, 라이브 화면 비율 ${aspects.length}곳 수정` : ""));
  return parts;
}

// IPA 종류를 판별하고 패치된 IPA를 조립한다.
import { GuidedError } from "./errors.js";
import { installHooks } from "./hooks.js";
import { resolveMethods } from "./il2cpp.js";
import { isEncrypted, isExecutable, isMachO64, MachO } from "./macho.js";
import { findPack } from "./pack.js";
import { parsePlist, serializePlist } from "./plist.js";
import { MACFIX_B64, MACFIX_NAME } from "./macfix.js";
import { SCENEFIX_B64, SCENEFIX_NAME } from "./scenefix.js";
import { EXTRA_TARGETS, readyFeatures } from "./extras.js";
import { EXTRAS_B64, EXTRAS_NAME } from "./extras-lib.js";
import { hookedIn, settingsPlist, TWEAK_TARGETS } from "./tweaks.js";
import { gunzip, parseZip, readEntry, readEntryHead, ZipBuilder } from "./zip.js";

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
 * hasFix, hasExtras: 서명 앱용 수정과 추가 기능이 이미 들어 있는지
 */
export async function inspect(file) {
  const entries = await parseZip(file);
  if (findPack(entries)) throw new GuidedError("게임이 아니라 한글패치 앱의 IPA입니다. 게임 IPA를 선택하세요.");
  const apps = new Set(entries.map(e => e.name.match(/^Payload\/([^/]+\.app)\//)?.[1]).filter(Boolean));
  if (apps.size !== 1) throw new GuidedError(apps.size ? "앱이 여러 개 들어 있는 IPA입니다. 게임만 들어 있는 IPA를 선택하세요." : "앱이 들어 있지 않은 파일입니다. 게임 IPA를 선택하세요.");
  const [app] = apps, prefix = `Payload/${app}/`;
  const byName = new Map(entries.map(e => [e.name, e]));
  const entry = rel => {
    const e = byName.get(prefix + rel);
    if (!e) throw new GuidedError("IPA에 필요한 파일이 빠져 있습니다. 다른 IPA로 다시 시도하세요.\n없는 파일: " + rel);
    return e;
  };
  const info = parsePlist(await readEntry(file, entry("Info.plist")));
  const text = k => (typeof info.get(k) === "string" ? info.get(k) : "");
  const exeName = text("CFBundleExecutable");
  if (!exeName || exeName.includes("/")) throw new Error("메인 실행 파일 이름을 읽을 수 없습니다.");
  const patched = entries.some(e => e.name.startsWith(prefix + "Frameworks/" + PLUGIN_HINT)), has = rel => byName.has(prefix + rel);

  const encrypted = [];
  for (const e of entries) {
    const rel = e.name.slice(prefix.length);
    if (!e.name.startsWith(prefix) || rel.endsWith("/") || guessMode(rel, exeName) !== MODE_EXEC) continue;
    const head = await readEntryHead(file, e, HEAD);
    if (isMachO64(head) && isEncrypted(head)) encrypted.push(rel);
  }
  return {
    kind: patched ? "patched" : "game", entries, app, prefix, entry, has, info, exeName, encrypted,
    hasFix: has("Frameworks/" + SCENEFIX_NAME), hasExtras: [MACFIX_NAME, EXTRAS_NAME].some(n => has("Frameworks/" + n)),
    bundleId: text("CFBundleIdentifier"), version: text("CFBundleShortVersionString") || text("CFBundleVersion"),
  };
}

/** 패치할 수 없는 IPA면 예외. 확장 기능(PlugIns)만 암호화가 남은 경우는 경고로 넘긴다. */
export function assertConvertible({ kind, bundleId, encrypted }) {
  if (kind === "game" && bundleId !== BUNDLE_ID) throw new GuidedError(`다른 앱의 IPA입니다(${bundleId}). 학원 아이돌마스터 IPA를 선택하세요.`);
  if (encrypted.some(r => !r.startsWith("PlugIns/")))
    throw new GuidedError("App Store 암호화(FairPlay)가 걸려 있어 패치할 수 없습니다. 암호화되지 않은 IPA를 선택하세요.");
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
  if (hits.length !== 1) throw new Error("이 한글패치 버전의 플러그인 구조는 아직 지원하지 않습니다.");
  m.v.setUint32(hits[0], 0xd503201f, true);
  m.stripSignature();
  if (!m.loadLibrary("@loader_path/" + ADAPTER_NAME)) throw new Error("플러그인에 이미 어댑터가 연결되어 있습니다.");
  return m.u8;
}

function editedInfo(info, full, extras) {
  const out = new Map(info);
  if (full) {
    out.set("CFBundleDisplayName", DISPLAY_NAME);
    out.set("UIFileSharingEnabled", true);
    out.set("LSSupportsOpeningDocumentsInPlace", true);
  }
  if (!extras) return serializePlist(out);
  out.set("CADisableMinimumFrameDurationOnPhone", true); // iPhone에서 60프레임을 넘기려면 필요하다
  // iPadOS 27부터는 보통 앱처럼 창 크기를 바꿀 수 있게 한다. 그 전 버전에서는 게임이 정한 대로 전체 화면만 쓴다.
  out.set("UIRequiresFullScreenIgnoredStartingWithVersion", "27.0");
  out.set("UISupportedInterfaceOrientations~ipad", ["Portrait", "PortraitUpsideDown", "LandscapeLeft", "LandscapeRight"].map(o => "UIInterfaceOrientation" + o));
  return serializePlist(out);
}

const b64ToBytes = b64 => Uint8Array.from(atob(b64), c => c.charCodeAt(0));

/**
 * 순정 게임이면 Localify 패치와 서명 앱용 수정(GKSceneFix)을, 이미 패치된 IPA면 그 수정만 넣는다.
 * @param opts {loadPack, extras, log} loadPack은 순정 게임일 때만 부른다. extras는 추가 기능(GKMacFix, GKExtras)을 넣을지 정한다.
 */
export async function convert(file, { loadPack, extras = true, log = () => {} }) {
  log("IPA 확인 중…");
  const ipa = await inspect(file);
  const { prefix, entry, has, exeName, encrypted } = ipa, full = ipa.kind === "game";
  log(`앱: ${ipa.app} ${ipa.version} (항목 ${ipa.entries.length}개)`);
  assertConvertible(ipa);
  if (!extras && ipa.hasExtras) throw new GuidedError("이미 추가 기능이 들어 있는 IPA라서 뺄 수 없습니다. ‘추가 기능 넣기’를 켜거나 원본 게임 IPA를 선택하세요.");
  if (encrypted.length) log(`암호화가 남은 확장 기능이 있습니다(${encrypted.join(", ")}). 설치되지 않으면 서명할 때 제외하세요.`, "warn");

  const replaced = new Map(), added = new Map();
  let pack = null, tweaks;
  if (full) {
    log("한글패치 파일 받는 중…");
    pack = await loadPack();
    log(`한글패치 ${pack.version} (플러그인 ${pack.pluginVersion}) 적용`);
    const unity = await patchUnity(file, entry, pack, extras, log);
    tweaks = new Set([...unity.tweaks.map(t => t.id), ...unity.features]);
    replaced.set(UNITY, { data: unity.parts, mode: MODE_EXEC, compress: true });
    added.set("Frameworks/" + PLUGIN_NAME, { data: preparePlugin(pack.files["plugin.bin"]), mode: MODE_EXEC, compress: true });
    added.set("Frameworks/" + ADAPTER_NAME, { data: pack.files["adapter.bin"], mode: MODE_EXEC, compress: true });
    for (const f of ["il2cpp.bin", "il2cpp_map.json", "translation-seed.zip"]) added.set("GKPatchData/" + f, { data: pack.files[f], mode: MODE_FILE, compress: true });
    // 첫 실행 때 플러그인이 이 게임 버전에 맞는 데이터를 새로 받게 하는 표시
    added.set("GKPatchData/gameVersion.txt", { data: new TextEncoder().encode("refresh-required"), mode: MODE_FILE });
  }

  const settings = "Settings.bundle/Root.plist", old = ipa.entries.find(e => e.name === prefix + settings);
  if (!full && old) tweaks = hookedIn(new TextDecoder().decode(await readEntry(file, old))); // 이 페이지에서 만든 IPA를 다시 패치하는 경우
  replaced.set("Info.plist", { data: editedInfo(ipa.info, full, extras), mode: MODE_FILE, compress: true });
  if (extras) added.set(settings, { data: settingsPlist(tweaks), mode: MODE_FILE });

  const raw = await readEntry(file, entry(exeName));
  if (!isExecutable(raw)) throw new Error("메인 실행 파일 형식이 올바르지 않습니다.");
  const exe = new MachO(raw);
  const planted = extras && (full || has("Frameworks/" + EXTRAS_NAME)); // GKExtras는 이 페이지가 심은 자리가 있어야 동작한다
  if (full) exe.stripSignature();
  const loads = [
    full && exe.loadLibrary("@executable_path/Frameworks/" + PLUGIN_NAME),
    exe.loadLibrary("@executable_path/Frameworks/" + SCENEFIX_NAME, n => n.includes(PLUGIN_HINT)),
    extras && exe.loadLibrary("@executable_path/Frameworks/" + MACFIX_NAME),
    planted && exe.loadLibrary("@executable_path/Frameworks/" + EXTRAS_NAME),
  ];
  const raised = extras && exe.raiseSdk(27, 1); // iPhone Duo의 두 화면과 iPad 창을 꽉 채우려면 필요하다
  if (raised || loads.some(Boolean)) replaced.set(exeName, { data: exe.u8, mode: MODE_EXEC });
  log(loads.some(Boolean) ? "메인 실행 파일에 로드 명령 추가" : "이미 로드 명령이 있어 그대로 둡니다.");
  added.set("Frameworks/" + SCENEFIX_NAME, { data: b64ToBytes(SCENEFIX_B64), mode: MODE_EXEC });
  if (extras) added.set("Frameworks/" + MACFIX_NAME, { data: b64ToBytes(MACFIX_B64), mode: MODE_EXEC, compress: true });
  if (planted) added.set("Frameworks/" + EXTRAS_NAME, { data: await gunzip(b64ToBytes(EXTRAS_B64)), mode: MODE_EXEC, compress: true });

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
  if (fixed) log(`권한 정보가 빠진 파일 ${fixed}개 수정 (실행 파일·dylib 0755)`);
  const fresh = [...added.keys()].filter(rel => !has(rel));
  log(fresh.length ? "추가한 파일: " + fresh.join(", ") : "새로 추가한 파일은 없습니다.");
  return { blob: zip.finish(), version: ipa.version, localify: pack?.version ?? null };
}

async function patchUnity(file, entry, pack, withExtras, log) {
  log("게임 코드 읽는 중…");
  const unity = new MachO(await readEntry(file, entry(UNITY)));
  const metadata = await readEntry(file, entry(METADATA));
  const hooks = pack.methods.length;
  const addrs = resolveMethods(unity, metadata, withExtras ? [...pack.methods, ...TWEAK_TARGETS, ...EXTRA_TARGETS] : pack.methods);
  log(`후킹할 메서드 ${hooks}개를 모두 찾았습니다.`);
  if (!withExtras) {
    const { sites, parts } = installHooks(unity, addrs);
    log(`후킹 코드 ${sites.length}개 삽입`);
    return { parts, tweaks: [], features: [] };
  }
  const found = addrs.slice(hooks, hooks + TWEAK_TARGETS.length), more = addrs.slice(hooks + TWEAK_TARGETS.length), at = ({ call }) => call && found[TWEAK_TARGETS.findIndex(t => t.method === call)];
  const { sites, tweaks, extras, parts } = installHooks(unity, addrs.slice(0, hooks), {
    tweaks: TWEAK_TARGETS.map((t, id) => ({ id, addr: found[id], plain: t.plain, aspect: t.aspect, call: at(t) })).filter((t, id) => t.addr && (t.call || !TWEAK_TARGETS[id].call)),
    extras: [...new Set(more)].filter(Boolean),
  });
  const features = readyFeatures(more, new Set([...sites, ...tweaks, ...extras].map(s => s.site)));
  log(`후킹 코드 ${sites.length}개 삽입`);
  const missing = EXTRA_TARGETS.filter((t, i) => !more[i]);
  if (missing.length || tweaks.length < TWEAK_TARGETS.length)
    log(`이 게임 버전에서 쓸 수 없는 추가 기능은 뺐습니다.\n적용한 함수: ${TWEAK_TARGETS.length}개 중 ${tweaks.length}개\n찾지 못한 함수: ${missing.map(t => `${t.class}.${t.method}`).join(", ") || "없음"}`, "warn");
  return { parts, tweaks, features };
}

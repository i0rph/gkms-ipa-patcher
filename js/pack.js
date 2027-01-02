// 페이지에 들어 있는 Localify 패치 파일(localify/pack.zip)을 읽는다. 이 파일은 tools/make-pack.mjs로 만든다.
import { GuidedError } from "./errors.js";
import { parseZip, readEntry } from "./zip.js";

export const PACK_FILES = ["plugin.bin", "adapter.bin", "il2cpp.bin", "il2cpp_map.json", "translation-seed.zip"];
const PACK_RE = /^Payload\/([^/]+\.app)\/PatchPack\/profile\.json$/;
/** Localify(GakumasPatcher) IPA 안의 앱 이름. 아니면 null. */
export const findPack = entries => entries.map(e => e.name.match(PACK_RE)).find(Boolean)?.[1] ?? null;

/** @returns {version, pluginVersion, methods, files} */
export async function readPack(blob) {
  const byName = new Map((await parseZip(blob)).map(e => [e.name, e]));
  const info = JSON.parse(new TextDecoder().decode(await readEntry(blob, byName.get("pack.json")))), files = {};
  for (const f of PACK_FILES) files[f] = await readEntry(blob, byName.get(f));
  return { ...info, files };
}

export async function loadPack() {
  let blob;
  try {
    const res = await fetch(new URL("../localify/pack.zip", import.meta.url));
    if (!res.ok) throw new Error(res.status);
    blob = await res.blob();
  } catch {
    throw new GuidedError("한글패치 파일을 받지 못했습니다. 인터넷 연결을 확인하고 다시 시도하세요.");
  }
  return readPack(blob);
}

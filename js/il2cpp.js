// global-metadata.dat(v31)와 UnityFramework를 대조해 메서드 이름 → 네이티브 주소를 찾는다.
// 이름으로 찾으므로 게임이 업데이트돼 주소가 바뀌어도 그대로 동작한다.
import { cString, u64, view } from "./macho.js";

const METADATA_MAGIC = 0xfab11baf, METADATA_VERSION = 31;
const TYPE_SIZE = 88, METHOD_SIZE = 36, PARAM_SIZE = 12, IMAGE_SIZE = 40;
const SEP = "\x1f";
// 체인드 픽스업 포인터의 하위 36비트가 대상 주소다. 이 프레임워크는 데이터 영역까지 주소 = 파일 오프셋이다.
const target = (v, o) => v.getUint32(o, true) + (v.getUint32(o + 4, true) & 0xf) * 0x100000000;

const PRIMITIVES = {
  0x01: "Void", 0x02: "Boolean", 0x03: "Char", 0x04: "SByte", 0x05: "Byte", 0x06: "Int16", 0x07: "UInt16",
  0x08: "Int32", 0x09: "UInt32", 0x0a: "Int64", 0x0b: "UInt64", 0x0c: "Single", 0x0d: "Double", 0x0e: "String", 0x1c: "Object",
};

class Metadata {
  constructor(u8) {
    this.u8 = u8;
    this.v = view(u8);
    if (u8.length < 0xb0 || this.v.getUint32(0, true) !== METADATA_MAGIC) throw new Error("global-metadata.dat 형식이 올바르지 않습니다.");
    const ver = this.v.getUint32(4, true);
    if (ver !== METADATA_VERSION) throw new Error(`이 게임 버전의 메타데이터 형식(v${ver})은 아직 지원하지 않습니다.`);
    this.strings = this.#table(0x18, 1);
    this.methods = this.#table(0x30, METHOD_SIZE);
    this.params = this.#table(0x58, PARAM_SIZE);
    this.types = this.#table(0xa0, TYPE_SIZE);
    this.images = this.#table(0xa8, IMAGE_SIZE);
    if (!this.images.count || this.images.count > 0xfff) throw new Error("메타데이터 이미지 수가 올바르지 않습니다.");
    this.cache = new Map();
  }

  #table(h, size) {
    const off = this.v.getUint32(h, true), bytes = this.v.getUint32(h + 4, true);
    if (bytes % size || off + bytes > this.u8.length) throw new Error("메타데이터 표가 올바르지 않습니다.");
    return { off, count: bytes / size };
  }

  string(i) {
    let s = this.cache.get(i);
    if (s === undefined) {
      if (i >= this.strings.count) throw new Error("메타데이터 문자열 범위를 벗어났습니다.");
      s = cString(this.u8, this.strings.off + i);
      this.cache.set(i, s);
    }
    return s;
  }

  image(i) {
    const o = this.images.off + i * IMAGE_SIZE;
    const img = { name: this.string(this.v.getUint32(o, true)), start: this.v.getInt32(o + 8, true), count: this.v.getUint32(o + 12, true) };
    if (img.start < 0 || img.start + img.count > this.types.count) throw new Error("이미지의 타입 범위가 올바르지 않습니다.");
    return img;
  }

  type(i) {
    if (!(i < this.types.count)) throw new Error("타입 번호가 범위를 벗어났습니다.");
    const o = this.types.off + i * TYPE_SIZE;
    return {
      name: this.string(this.v.getUint32(o, true)), namespace: this.string(this.v.getUint32(o + 4, true)),
      methodStart: this.v.getInt32(o + 36, true), methodCount: this.v.getUint16(o + 64, true),
    };
  }

  method(i) {
    const o = this.methods.off + i * METHOD_SIZE;
    return {
      name: this.string(this.v.getUint32(o, true)), paramStart: this.v.getInt32(o + 16, true),
      token: this.v.getUint32(o + 24, true), paramCount: this.v.getUint16(o + 34, true),
    };
  }
}

/** 이미지 수와 모듈 이름으로 Il2CppCodeRegistration을 찾아 모듈별 메서드 포인터 표를 만든다. */
function findModules(macho, md, imageNames) {
  const { u8, v } = macho, n = imageNames.length, want = new Set(imageNames), size = u8.length;
  const words = new Uint32Array(u8.buffer, u8.byteOffset, size >> 2);
  let found = -1;
  for (let i = 0x78 >> 2; i * 4 + 0x18 < size; i += 2) {
    if (words[i] !== n || words[i + 1] !== 0) continue;
    const list = target(v, i * 4 + 8);
    if (list + n * 8 > size) continue;
    let hits = 0;
    const probe = Math.min(n, 8);
    try {
      for (let k = 0; k < probe; k++) {
        const mod = target(v, list + k * 8);
        if (mod + 0x18 > size || !want.has(cString(u8, target(v, mod), 0x80))) break;
        hits++;
      }
    } catch { /* 우연히 숫자만 같은 자리 */ }
    if (hits < probe) continue;
    if (found >= 0) throw new Error("IL2CPP 코드 등록 정보가 여러 개입니다.");
    found = list;
  }
  if (found < 0) throw new Error("IL2CPP 코드 등록 정보를 찾지 못했습니다.");

  const mods = new Map();
  for (let k = 0; k < n; k++) {
    const mod = target(v, found + k * 8);
    const m = { name: cString(u8, target(v, mod), 0x80), count: u64(v, mod + 8), ptrs: target(v, mod + 16) };
    if (m.count > 999999 || m.ptrs + m.count * 8 > size) throw new Error("메서드 포인터 표가 올바르지 않습니다.");
    if (mods.has(m.name)) throw new Error("중복된 IL2CPP 모듈: " + m.name);
    mods.set(m.name, m);
  }
  return mods;
}

/** 타입 정의 수가 두 번 나오는 자리로 Il2CppMetadataRegistration을 찾아 타입 표를 얻는다. */
function findTypes(macho, md) {
  const { u8, v } = macho, n = md.types.count, size = u8.length;
  const words = new Uint32Array(u8.buffer, u8.byteOffset, size >> 2);
  let found = null;
  for (let i = 0; i * 4 + 0x70 < size; i += 2) {
    if (words[i + 20] !== n || words[i + 24] !== n || words[i + 21] || words[i + 25]) continue;
    const count = u64(v, i * 4 + 0x30), ptrs = target(v, i * 4 + 0x38);
    if (count < 1001 || count >= 1000000 || ptrs + count * 8 >= size || target(v, ptrs) >= size) continue;
    if (found) throw new Error("IL2CPP 메타데이터 등록 정보가 여러 개입니다.");
    found = { count, ptrs };
  }
  if (!found) throw new Error("IL2CPP 메타데이터 등록 정보를 찾지 못했습니다.");
  return found;
}

function typeNamer(macho, md, types) {
  const { v, u8 } = macho;
  const defName = i => { const t = md.type(i); return t.namespace ? t.namespace + "." + t.name : t.name; };
  const nameAt = (o, depth) => {
    if (depth > 7 || o + 12 > u8.length) throw new Error("파라미터 타입이 올바르지 않습니다.");
    const kind = (v.getUint32(o + 8, true) >>> 16) & 0xff;
    if (PRIMITIVES[kind]) return PRIMITIVES[kind];
    switch (kind) {
      case 0x0f: return nameAt(target(v, o), depth + 1) + "*";
      case 0x1d: return nameAt(target(v, o), depth + 1) + "[]";
      case 0x11: case 0x12: return defName(u64(v, o));
      case 0x15: {
        const gc = target(v, o), inst = target(v, gc + 8);
        const argc = u64(v, inst), argv = target(v, inst + 8);
        if (argc > 31) throw new Error("제네릭 인자가 올바르지 않습니다.");
        const args = Array.from({ length: argc }, (_, i) => nameAt(target(v, argv + i * 8), depth + 1));
        return defName(u64(v, target(v, gc))) + "[" + args.join(",") + "]";
      }
      default: throw new Error("지원하지 않는 파라미터 타입입니다.");
    }
  };
  return i => {
    if (i < 0 || i >= types.count) throw new Error("파라미터 타입 번호가 범위를 벗어났습니다.");
    return nameAt(target(v, types.ptrs + i * 8), 0);
  };
}

/**
 * @param targets [{image, namespace, class, method, parameters}]
 * @returns 같은 순서의 네이티브 주소 배열. 하나라도 못 찾으면 예외.
 */
export function resolveMethods(macho, metadata, targets) {
  const md = new Metadata(metadata), { v } = macho;
  const images = Array.from({ length: md.images.count }, (_, i) => md.image(i));
  const modules = findModules(macho, md, images.map(i => i.name));
  const typeName = typeNamer(macho, md, findTypes(macho, md));
  const text = macho.segment("__TEXT");

  const wanted = new Map(), result = new Array(targets.length).fill(0);
  targets.forEach((t, i) => {
    const key = [t.image, t.namespace, t.class, t.method].join(SEP);
    if (!wanted.has(key)) wanted.set(key, []);
    wanted.get(key).push(i);
  });
  const wantedTypes = new Set(targets.map(t => [t.image, t.namespace, t.class].join(SEP)));

  for (const img of images) {
    const mod = modules.get(img.name);
    if (!mod) continue;
    for (let ti = img.start; ti < img.start + img.count; ti++) {
      const type = md.type(ti), prefix = [img.name, type.namespace, type.name].join(SEP);
      if (!type.methodCount || !wantedTypes.has(prefix)) continue;
      if (type.methodStart < 0 || type.methodStart + type.methodCount > md.methods.count) throw new Error("타입의 메서드 범위가 올바르지 않습니다.");
      for (let mi = type.methodStart; mi < type.methodStart + type.methodCount; mi++) {
        const m = md.method(mi), list = wanted.get(prefix + SEP + m.name);
        if (!list) continue;
        if (m.paramCount && (m.paramStart < 0 || m.paramStart + m.paramCount > md.params.count)) throw new Error("메서드 파라미터가 올바르지 않습니다.");
        let params;
        try {
          params = Array.from({ length: m.paramCount }, (_, i) => typeName(md.v.getInt32(md.params.off + (m.paramStart + i) * PARAM_SIZE + 8, true)));
        } catch { continue; } // 이름을 만들 수 없는 파라미터가 있는 다른 오버로드
        for (const i of list) {
          const want = targets[i].parameters;
          if (want.length !== params.length || want.some((p, k) => p !== params[k])) continue;
          const rid = m.token & 0xffffff, label = `${type.name}.${m.name}`;
          if (m.token >>> 24 !== 6 || !rid || rid > mod.count) throw new Error("네이티브 메서드 포인터가 없습니다: " + label);
          const addr = target(v, mod.ptrs + (rid - 1) * 8);
          if (addr % 4 || addr < text.vmaddr || addr - text.vmaddr >= text.vmsize) throw new Error("메서드 주소가 코드 영역 밖입니다: " + label);
          if (!v.getUint32(macho.offset(addr), true)) throw new Error("메서드 코드가 비어 있습니다: " + label);
          if (result[i]) throw new Error("같은 이름의 메서드가 여러 개입니다: " + label);
          result[i] = addr;
        }
      }
    }
  }
  const missing = targets.filter((_, i) => !result[i]);
  if (missing.length) throw new Error(`아직 지원하지 않는 게임 버전입니다. 이 페이지가 업데이트된 뒤 다시 시도하세요.\n찾지 못한 메서드 ${missing.length}개: ` + missing.map(t => `${t.class}.${t.method}(${t.parameters.join(", ")})`).join(" / "));
  return result;
}

// global-metadata.dat(v31)와 UnityFramework를 대조해 메서드 이름 → 네이티브 주소를 찾는다.
// 이름으로 찾으므로 게임이 업데이트돼 주소가 바뀌어도 그대로 동작한다.
import { GuidedError } from "./errors.js";
import { cString, u64, view } from "./macho.js";

const METADATA_MAGIC = 0xfab11baf, METADATA_VERSION = 31;
const TYPE_SIZE = 88, METHOD_SIZE = 36, PARAM_SIZE = 12, FIELD_SIZE = 12, IMAGE_SIZE = 40;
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
    if (ver !== METADATA_VERSION) throw new GuidedError(`아직 지원하지 않는 게임 버전입니다. 이 페이지가 업데이트된 뒤 다시 시도하세요.\n메타데이터 형식: v${ver}`);
    this.strings = this.#table(0x18, 1);
    this.methods = this.#table(0x30, METHOD_SIZE);
    this.params = this.#table(0x58, PARAM_SIZE);
    this.fields = this.#table(0x60, FIELD_SIZE);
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
      fieldStart: this.v.getInt32(o + 32, true), fieldCount: this.v.getUint16(o + 68, true),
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
  let found = -1, base = 0;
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
    base = i * 4 - 0x78;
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
  mods.generics = { count: u64(v, base + 0x10), ptrs: target(v, base + 0x18) };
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
    found = { count, ptrs, fields: target(v, i * 4 + 0x58), sizes: target(v, i * 4 + 0x68),
      insts: { count: u64(v, i * 4 + 0x10), ptrs: target(v, i * 4 + 0x18) }, table: { count: u64(v, i * 4 + 0x20), at: target(v, i * 4 + 0x28) }, specs: { count: u64(v, i * 4 + 0x40), at: target(v, i * 4 + 0x48) } };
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
 * 제네릭 클래스의 메서드는 모듈 표에 주소가 없다. 참조 타입끼리는 인자를 모두 object로 둔 코드 하나를 같이 쓰므로 그 주소를 찾는다.
 * @param wanted Map(메서드 정의 번호 → 결과를 넣을 자리들)
 */
function resolveShared(macho, modules, types, wanted, result) {
  const { v, u8 } = macho, { specs, table, insts } = types, { generics } = modules;
  if (specs.at + specs.count * 12 > u8.length || table.at + table.count * 16 > u8.length || generics.ptrs + generics.count * 8 > u8.length) return;
  const isObject = n => {
    if (n < 0 || n >= insts.count) return false;
    const inst = target(v, insts.ptrs + n * 8), argc = u64(v, inst), argv = target(v, inst + 8);
    for (let k = 0; k < argc; k++) if (((v.getUint32(target(v, argv + k * 8) + 8, true) >>> 16) & 0xff) !== 0x1c) return false;
    return argc > 0;
  };
  const found = new Map();
  for (let i = 0; i < specs.count; i++) {
    const o = specs.at + i * 12, def = v.getInt32(o, true);
    if (wanted.has(def) && v.getInt32(o + 8, true) === -1 && isObject(v.getInt32(o + 4, true))) found.set(i, def);
  }
  for (let i = 0; i < table.count; i++) {
    const o = table.at + i * 16, def = found.get(v.getInt32(o, true)), n = v.getInt32(o + 4, true);
    if (def === undefined || n < 0 || n >= generics.count) continue;
    for (const k of wanted.get(def)) result[k] = target(v, generics.ptrs + n * 8);
  }
}

/**
 * 파라미터 대신 argc(개수)를 주면 그 개수인 첫 메서드를, shared면 제네릭 클래스의 공용 코드를 찾는다.
 * class와 method가 *로 끝나면 그 앞부분만 비교한다(컴파일러가 번호를 붙이는 이름용).
 * @param targets [{image, namespace, class, method, parameters, optional}] 메서드 대신 field를 주면 객체 안에서 그 필드가 있는 자리를, size를 주면 객체의 크기를 찾는다(둘 다 머리 0x10 포함).
 * @returns 같은 순서의 네이티브 주소(필드는 오프셋, size는 크기) 배열. 하나라도 못 찾으면 예외. optional이면 예외 대신 0.
 */
export function resolveMethods(macho, metadata, targets) {
  const md = new Metadata(metadata), { v } = macho;
  const images = Array.from({ length: md.images.count }, (_, i) => md.image(i));
  const modules = findModules(macho, md, images.map(i => i.name));
  const types = findTypes(macho, md), typeName = typeNamer(macho, md, types);
  const text = macho.segment("__TEXT");

  const wanted = new Map(), result = new Array(targets.length).fill(0);
  targets.forEach((t, i) => {
    const key = [t.image, t.namespace, t.class, t.size ? "##" : t.field ? "#" + t.field : t.method].join(SEP);
    if (!wanted.has(key)) wanted.set(key, []);
    wanted.get(key).push(i);
  });
  const wantedTypes = new Set(targets.map(t => [t.image, t.namespace, t.class].join(SEP)));
  const loose = targets.flatMap((t, i) => (t.class.endsWith("*") ? [{ ...t, i, cls: t.class.slice(0, -1), start: t.method.slice(0, -1) }] : []));
  const looseImages = new Set(loose.map(t => t.image)), shared = new Map();
  const address = (mod, m, label) => {
    const rid = m.token & 0xffffff;
    if (m.token >>> 24 !== 6 || !rid || rid > mod.count) throw new Error("네이티브 메서드 포인터가 없습니다: " + label);
    const addr = target(v, mod.ptrs + (rid - 1) * 8);
    if (addr % 4 || addr < text.vmaddr || addr - text.vmaddr >= text.vmsize) throw new Error("메서드 주소가 코드 영역 밖입니다: " + label);
    if (!v.getUint32(macho.offset(addr), true)) throw new Error("메서드 코드가 비어 있습니다: " + label);
    return addr;
  };

  for (const img of images) {
    const mod = modules.get(img.name);
    if (!mod) continue;
    for (let ti = img.start; ti < img.start + img.count; ti++) {
      const type = md.type(ti), prefix = [img.name, type.namespace, type.name].join(SEP);
      if (looseImages.has(img.name)) for (const t of loose) {
        if (t.image !== img.name || t.namespace !== type.namespace || !type.name.startsWith(t.cls)) continue;
        for (let mi = type.methodStart; mi < type.methodStart + type.methodCount; mi++) {
          const m = md.method(mi);
          if (m.name.startsWith(t.start) && m.paramCount === t.argc) result[t.i] = result[t.i] ? -1 : address(mod, m, m.name);
        }
      }
      if (!wantedTypes.has(prefix)) continue;
      for (const i of wanted.get(prefix + SEP + "##") ?? []) result[i] = v.getUint32(target(v, types.sizes + ti * 8), true);
      for (let k = 0; k < type.fieldCount; k++) {
        const list = wanted.get(prefix + SEP + "#" + md.string(md.v.getUint32(md.fields.off + (type.fieldStart + k) * FIELD_SIZE, true)));
        for (const i of list ?? []) result[i] = v.getInt32(target(v, types.fields + ti * 8) + k * 4, true);
      }
      if (!type.methodCount) continue;
      if (type.methodStart < 0 || type.methodStart + type.methodCount > md.methods.count) throw new Error("타입의 메서드 범위가 올바르지 않습니다.");
      for (let mi = type.methodStart; mi < type.methodStart + type.methodCount; mi++) {
        const m = md.method(mi), all = wanted.get(prefix + SEP + m.name);
        if (!all) continue;
        for (const i of all) {
          if (targets[i].argc !== m.paramCount || result[i]) continue;
          if (!targets[i].shared) result[i] = address(mod, m, `${type.name}.${m.name}`);
          else if (![...shared.values()].some(l => l.includes(i))) shared.set(mi, [...(shared.get(mi) ?? []), i]);
        }
        const list = all.filter(i => targets[i].argc === undefined);
        if (!list.length) continue;
        if (m.paramCount && (m.paramStart < 0 || m.paramStart + m.paramCount > md.params.count)) throw new Error("메서드 파라미터가 올바르지 않습니다.");
        let params;
        try {
          params = Array.from({ length: m.paramCount }, (_, i) => typeName(md.v.getInt32(md.params.off + (m.paramStart + i) * PARAM_SIZE + 8, true)));
        } catch { continue; } // 이름을 만들 수 없는 파라미터가 있는 다른 오버로드
        for (const i of list) {
          const want = targets[i].parameters;
          if (want.length !== params.length || want.some((p, k) => p !== params[k])) continue;
          const label = `${type.name}.${m.name}`, addr = address(mod, m, label);
          if (result[i] && !targets[i].optional) throw new Error("같은 이름의 메서드가 여러 개입니다: " + label);
          result[i] = result[i] ? -1 : addr; // 없어도 되는 것이 여러 개면 어느 것인지 알 수 없으므로 쓰지 않는다
        }
      }
    }
  }
  if (shared.size) resolveShared(macho, modules, types, shared, result);
  const missing = targets.filter((t, i) => !result[i] && !t.optional);
  if (missing.length) throw new GuidedError(`아직 지원하지 않는 게임 버전입니다. 이 페이지가 업데이트된 뒤 다시 시도하세요.\n찾지 못한 메서드 ${missing.length}개: ` + missing.map(t => `${t.class}.${t.method}(${t.parameters.join(", ")})`).join(" / "));
  return result.map(addr => Math.max(addr, 0));
}

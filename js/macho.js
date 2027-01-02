// thin arm64 Mach-O 읽기·수정. 큰 파일을 복사하지 않도록 받은 버퍼를 제자리에서 고친다.
const enc = new TextEncoder(), dec = new TextDecoder();

export const LC = {
  SYMTAB: 0x2, DYSYMTAB: 0xb, LOAD_DYLIB: 0xc, LOAD_WEAK_DYLIB: 0x80000018, SEGMENT_64: 0x19,
  CODE_SIGNATURE: 0x1d, SEGMENT_SPLIT_INFO: 0x1e, DYLD_INFO: 0x22, DYLD_INFO_ONLY: 0x80000022,
  FUNCTION_STARTS: 0x26, DATA_IN_CODE: 0x29, DYLIB_CODE_SIGN_DRS: 0x2b, ENCRYPTION_INFO_64: 0x2c,
  LINKER_OPTIMIZATION_HINT: 0x2e, BUILD_VERSION: 0x32, DYLD_EXPORTS_TRIE: 0x80000033, DYLD_CHAINED_FIXUPS: 0x80000034,
};
export const PAGE = 0x4000;
export const alignUp = (n, a) => Math.ceil(n / a) * a;

export const view = u8 => new DataView(u8.buffer, u8.byteOffset, u8.byteLength);
export const u64 = (v, o) => v.getUint32(o, true) + v.getUint32(o + 4, true) * 0x100000000;
export const setU64 = (v, o, n) => { v.setUint32(o, n >>> 0, true); v.setUint32(o + 4, Math.floor(n / 0x100000000), true); };

export function cString(u8, off, max = 0x200) {
  const end = Math.min(u8.length, off + max);
  let z = off;
  while (z < end && u8[z]) z++;
  if (z >= end) throw new Error("문자열이 끝나지 않습니다.");
  return dec.decode(u8.subarray(off, z));
}

export const isMachO64 = u8 => u8.length >= 32 && view(u8).getUint32(0, true) === 0xfeedfacf;
export const isExecutable = u8 => isMachO64(u8) && view(u8).getUint32(12, true) === 2;

export function readCommands(u8) {
  const v = view(u8), n = v.getUint32(16, true), end = 32 + v.getUint32(20, true), out = [];
  if (n > 0x7ff || end > u8.length) throw new Error("Mach-O 로드 명령이 올바르지 않습니다.");
  let off = 32;
  for (let i = 0; i < n; i++) {
    const cmd = v.getUint32(off, true), size = v.getUint32(off + 4, true);
    if (size < 8 || off + size > end) throw new Error("Mach-O 로드 명령이 올바르지 않습니다.");
    out.push({ off, cmd, size });
    off += size;
  }
  return out;
}

/** App Store(FairPlay) 암호화가 남아 있는지. 헤더만 있으면 판단할 수 있다. */
export function isEncrypted(u8) {
  const v = view(u8);
  return readCommands(u8).some(c => c.cmd === LC.ENCRYPTION_INFO_64 && v.getUint32(c.off + 16, true) !== 0);
}

export class EncryptedError extends Error {}

export class MachO {
  constructor(u8) {
    if (!isMachO64(u8) || view(u8).getUint32(4, true) !== 0x0100000c) throw new Error("arm64 단일 아키텍처 Mach-O만 지원합니다.");
    if (isEncrypted(u8)) throw new EncryptedError("App Store 암호화(FairPlay)가 남아 있는 파일입니다.");
    this.u8 = u8;
    this.v = view(u8);
  }

  #resize(n) {
    if (n > this.u8.length) throw new Error("Mach-O 크기가 올바르지 않습니다.");
    this.u8 = this.u8.subarray(0, n);
    this.v = view(this.u8);
  }

  commands() { return readCommands(this.u8); }

  segments() {
    const out = [];
    for (const c of this.commands()) {
      if (c.cmd !== LC.SEGMENT_64) continue;
      const nameEnd = this.u8.subarray(c.off + 8, c.off + 24).indexOf(0);
      out.push({
        off: c.off, size: c.size,
        name: dec.decode(this.u8.subarray(c.off + 8, c.off + 8 + (nameEnd < 0 ? 16 : nameEnd))),
        vmaddr: u64(this.v, c.off + 24), vmsize: u64(this.v, c.off + 32),
        fileoff: u64(this.v, c.off + 40), filesize: u64(this.v, c.off + 48),
        nsects: this.v.getUint32(c.off + 64, true),
      });
    }
    return out;
  }

  segment(name) {
    const s = this.segments().find(s => s.name === name);
    if (!s) throw new Error("세그먼트가 없습니다: " + name);
    return s;
  }

  /** 가상 주소 → 파일 오프셋 */
  offset(addr) {
    this.map ??= this.segments().filter(s => s.filesize);
    for (const s of this.map) if (addr >= s.vmaddr && addr - s.vmaddr < s.filesize) return addr - s.vmaddr + s.fileoff;
    throw new Error("매핑되지 않은 주소: 0x" + addr.toString(16));
  }

  section(seg, sect) {
    const s = this.segment(seg);
    for (let i = 0; i < s.nsects; i++) {
      const o = s.off + 72 + 80 * i;
      const raw = this.u8.subarray(o, o + 16), z = raw.indexOf(0);
      if (dec.decode(z < 0 ? raw : raw.subarray(0, z)) === sect)
        return this.u8.subarray(this.v.getUint32(o + 48, true), this.v.getUint32(o + 48, true) + u64(this.v, o + 40));
    }
    throw new Error("섹션이 없습니다: " + seg + "," + sect);
  }

  command(c) { return this.u8.slice(c.off, c.off + c.size); }

  replaceCommands(list) {
    let first = this.u8.length;
    for (const s of this.segments())
      for (let i = 0; i < s.nsects; i++) {
        const so = this.v.getUint32(s.off + 72 + 80 * i + 48, true);
        if (so && so < first) first = so;
      }
    const total = list.reduce((s, c) => s + c.length, 0);
    if (32 + total > first) throw new Error("실행 파일 헤더에 여유 공간이 없습니다.");
    this.u8.fill(0, 32, Math.max(32 + this.v.getUint32(20, true), 32 + total));
    let off = 32;
    for (const c of list) { this.u8.set(c, off); off += c.length; }
    this.v.setUint32(16, list.length, true);
    this.v.setUint32(20, total, true);
    this.map = null;
  }

  /** 기존 서명을 떼어낸다. 어차피 설치할 때 다시 서명한다. */
  stripSignature() {
    const keep = [];
    let size = this.u8.length;
    for (const c of this.commands()) {
      if (c.cmd !== LC.CODE_SIGNATURE) { keep.push(this.command(c)); continue; }
      const off = this.v.getUint32(c.off + 8, true), end = off + this.v.getUint32(c.off + 12, true);
      if (end > this.u8.length) throw new Error("코드 서명 범위가 올바르지 않습니다.");
      for (let i = end; i < this.u8.length; i++) if (this.u8[i]) throw new Error("서명 뒤에 알 수 없는 데이터가 있습니다.");
      size = off;
    }
    this.replaceCommands(keep);
    const le = this.segment("__LINKEDIT");
    if (size < le.fileoff) throw new Error("서명이 코드 영역과 겹칩니다.");
    this.#resize(size);
    setU64(this.v, le.off + 48, size - le.fileoff);
    setU64(this.v, le.off + 32, alignUp(size - le.fileoff, PAGE));
  }

  dylibName(c) { return cString(this.u8, c.off + this.v.getUint32(c.off + 8, true), c.size); }

  hasLibrary(path) {
    return this.commands().some(c => (c.cmd === LC.LOAD_DYLIB || c.cmd === LC.LOAD_WEAK_DYLIB) && this.dylibName(c) === path);
  }

  /** LC_LOAD_DYLIB 추가. before에 맞는 라이브러리가 있으면 그 앞에, 없으면 맨 끝에 넣는다. */
  loadLibrary(path, before = () => false) {
    if (this.hasLibrary(path)) return false;
    const name = enc.encode(path);
    const lc = new Uint8Array(alignUp(24 + name.length + 1, 8)), lv = view(lc);
    lv.setUint32(0, LC.LOAD_DYLIB, true); lv.setUint32(4, lc.length, true); lv.setUint32(8, 24, true);
    lv.setUint32(12, 2, true); lv.setUint32(16, 0x10000, true); lv.setUint32(20, 0x10000, true);
    lc.set(name, 24);
    const cmds = this.commands();
    const list = cmds.map(c => this.command(c));
    const at = cmds.findIndex(c => (c.cmd === LC.LOAD_DYLIB || c.cmd === LC.LOAD_WEAK_DYLIB) && before(this.dylibName(c)));
    list.splice(at < 0 ? list.length : at, 0, lc);
    this.replaceCommands(list);
    return true;
  }

  /** 빌드에 쓴 SDK 버전 표시를 올린다. iOS는 이 값을 보고 앱에 새 화면 동작을 적용할지 정한다. 이미 같거나 높으면 false. */
  raiseSdk(major, minor) {
    const c = this.commands().find(c => c.cmd === LC.BUILD_VERSION), want = (major << 16) | (minor << 8);
    if (!c || this.v.getUint32(c.off + 16, true) >= want) return false;
    this.v.setUint32(c.off + 16, want, true);
    return true;
  }

  symbol(name) {
    const c = this.commands().find(c => c.cmd === LC.SYMTAB);
    if (c) {
      const symoff = this.v.getUint32(c.off + 8, true), nsyms = this.v.getUint32(c.off + 12, true), stroff = this.v.getUint32(c.off + 16, true);
      const want = enc.encode(name + "\0");
      for (let i = 0; i < nsyms; i++) {
        const o = symoff + 16 * i, s = stroff + this.v.getUint32(o, true);
        if (!u64(this.v, o + 8)) continue;
        let k = 0;
        while (k < want.length && this.u8[s + k] === want[k]) k++;
        if (k === want.length) return u64(this.v, o + 8);
      }
    }
    throw new Error("심볼을 찾을 수 없습니다: " + name);
  }

  /** LC_FUNCTION_STARTS를 풀어 함수 시작 주소를 오름차순으로 돌려준다. */
  *functionStarts() {
    const c = this.commands().find(c => c.cmd === LC.FUNCTION_STARTS);
    if (!c) throw new Error("함수 시작 표가 없습니다.");
    let p = this.v.getUint32(c.off + 8, true);
    const end = p + this.v.getUint32(c.off + 12, true);
    let addr = this.segment("__TEXT").vmaddr;
    while (p < end) {
      let delta = 0, mul = 1, b;
      do { b = this.u8[p++]; delta += (b & 0x7f) * mul; mul *= 128; } while (b & 0x80 && p < end);
      if (!delta) return;
      addr += delta;
      yield addr;
    }
  }

  /** 각 시작 주소가 속한 함수의 끝(다음 함수 시작)을 한 번의 순회로 구한다. */
  functionEnds(addrs) {
    const sorted = [...new Set(addrs)].sort((a, b) => a - b), ends = new Map();
    let i = 0, prev = -1;
    for (const a of this.functionStarts()) {
      while (i < sorted.length && sorted[i] < a) {
        if (sorted[i] !== prev) throw new Error("함수 경계를 찾지 못했습니다: 0x" + sorted[i].toString(16));
        ends.set(sorted[i++], a);
      }
      if (i >= sorted.length) break;
      prev = a;
    }
    if (i === sorted.length - 1 && sorted[i] === prev) { // 파일의 마지막 함수
      const text = this.section("__TEXT", "__text");
      ends.set(sorted[i++], text.byteOffset - this.u8.byteOffset + text.length + this.segment("__TEXT").vmaddr);
    }
    if (i < sorted.length) throw new Error("함수 경계를 찾지 못했습니다: 0x" + sorted[i].toString(16));
    return ends;
  }
}

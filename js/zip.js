// IPA(ZIP) 읽기·쓰기. 바꾸지 않는 항목은 압축된 바이트를 그대로 이어 붙인다.
import { GuidedError } from "./errors.js";

const enc = new TextEncoder(), dec = new TextDecoder();
const DAMAGED = "IPA가 손상되었습니다. 다시 다운로드해 선택하세요.\n"; // 둘째 줄부터는 로그에만 남는다

const CRC_TABLES = (() => {
  const t = Array.from({ length: 8 }, () => new Uint32Array(256));
  for (let n = 0; n < 256; n++) {
    let c = n;
    for (let k = 0; k < 8; k++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1;
    t[0][n] = c >>> 0;
  }
  for (let n = 0; n < 256; n++)
    for (let k = 1; k < 8; k++) t[k][n] = (t[k - 1][n] >>> 8) ^ t[0][t[k - 1][n] & 0xff];
  return t;
})();

/** 여러 조각에 걸쳐 이어서 계산할 수 있는 CRC-32. */
export function crc32(u8, seed = 0) {
  const [t0, t1, t2, t3, t4, t5, t6, t7] = CRC_TABLES;
  let c = ~seed, i = 0;
  const end8 = u8.length - (u8.length % 8);
  for (; i < end8; i += 8) {
    c ^= u8[i] | (u8[i + 1] << 8) | (u8[i + 2] << 16) | (u8[i + 3] << 24);
    c = t7[c & 0xff] ^ t6[(c >>> 8) & 0xff] ^ t5[(c >>> 16) & 0xff] ^ t4[c >>> 24] ^
        t3[u8[i + 4]] ^ t2[u8[i + 5]] ^ t1[u8[i + 6]] ^ t0[u8[i + 7]];
  }
  for (; i < u8.length; i++) c = t0[(c ^ u8[i]) & 0xff] ^ (c >>> 8);
  return ~c >>> 0;
}

const bytesOf = async blob => new Uint8Array(await blob.arrayBuffer());

export async function parseZip(file) {
  const size = file.size;
  const tail = await bytesOf(file.slice(size - Math.min(size, 65535 + 22)));
  const tv = new DataView(tail.buffer);
  let eocd = -1;
  for (let i = tail.length - 22; i >= 0; i--) if (tv.getUint32(i, true) === 0x06054b50) { eocd = i; break; }
  if (eocd < 0) throw new GuidedError("IPA를 읽을 수 없습니다. 파일이 손상되었거나 IPA가 아닙니다. IPA를 다시 다운로드해 선택하세요.");
  const count = tv.getUint16(eocd + 10, true);
  const cdSize = tv.getUint32(eocd + 12, true);
  const cdOff = tv.getUint32(eocd + 16, true);
  if (count === 0xffff || cdSize === 0xffffffff || cdOff === 0xffffffff) throw new Error("ZIP64 형식은 지원하지 않습니다.");

  const cd = await bytesOf(file.slice(cdOff, cdOff + cdSize));
  const v = new DataView(cd.buffer);
  const entries = [];
  let p = 0;
  for (let i = 0; i < count; i++) {
    if (p + 46 > cd.length || v.getUint32(p, true) !== 0x02014b50) throw new GuidedError(DAMAGED + "중앙 디렉터리 손상");
    const nameLen = v.getUint16(p + 28, true), extraLen = v.getUint16(p + 30, true), commLen = v.getUint16(p + 32, true);
    const e = {
      flags: v.getUint16(p + 8, true), method: v.getUint16(p + 10, true),
      time: v.getUint16(p + 12, true), date: v.getUint16(p + 14, true),
      crc: v.getUint32(p + 16, true), csize: v.getUint32(p + 20, true), usize: v.getUint32(p + 24, true),
      extAttr: v.getUint32(p + 38, true), offset: v.getUint32(p + 42, true),
      name: dec.decode(cd.subarray(p + 46, p + 46 + nameLen)),
      raw: cd.slice(p, p + 46 + nameLen + extraLen + commLen),
    };
    if (e.csize === 0xffffffff || e.usize === 0xffffffff || e.offset === 0xffffffff) throw new Error("ZIP64 항목은 지원하지 않습니다.");
    if (e.flags & 1) throw new GuidedError("암호가 걸린 파일은 사용할 수 없습니다. 암호가 없는 IPA를 선택하세요.");
    entries.push(e);
    p += 46 + nameLen + extraLen + commLen;
  }
  const byOff = [...entries].sort((a, b) => a.offset - b.offset);
  byOff.forEach((e, i) => { e.spanEnd = i + 1 < byOff.length ? byOff[i + 1].offset : cdOff; });
  return entries;
}

async function entryStream(file, e) {
  const h = await bytesOf(file.slice(e.offset, e.offset + 30));
  const hv = new DataView(h.buffer);
  if (h.length < 30 || hv.getUint32(0, true) !== 0x04034b50) throw new GuidedError(DAMAGED + "로컬 헤더 손상: " + e.name);
  const start = e.offset + 30 + hv.getUint16(26, true) + hv.getUint16(28, true);
  const body = file.slice(start, start + e.csize).stream();
  if (e.method === 0) return body;
  if (e.method !== 8) throw new Error("지원하지 않는 압축 방식: " + e.name);
  if (typeof DecompressionStream === "undefined") throw new GuidedError("이 브라우저에서는 IPA의 압축을 풀 수 없습니다. 최신 Safari나 Chrome을 사용하세요.");
  return body.pipeThrough(new DecompressionStream("deflate-raw"));
}

/** gzip으로 줄여 둔 바이트를 푼다. */
export const gunzip = async bytes => new Uint8Array(await new Response(new Blob([bytes]).stream().pipeThrough(new DecompressionStream("gzip"))).arrayBuffer());

/** 항목 전체를 읽는다. 결과 버퍼를 미리 한 번만 잡아 큰 파일도 사본 없이 푼다. */
export async function readEntry(file, e) {
  const out = new Uint8Array(e.usize);
  const reader = (await entryStream(file, e)).getReader();
  let pos = 0;
  for (;;) {
    const { done, value } = await reader.read();
    if (done) break;
    if (pos + value.length > out.length) throw new GuidedError(DAMAGED + "압축 해제 크기 불일치: " + e.name);
    out.set(value, pos);
    pos += value.length;
  }
  if (pos !== out.length || crc32(out) !== e.crc) throw new GuidedError(DAMAGED + "CRC 불일치: " + e.name);
  return out;
}

/** 앞부분 n바이트만 읽는다(암호화 여부 확인처럼 헤더만 필요할 때). */
export async function readEntryHead(file, e, n) {
  const want = Math.min(n, e.usize), out = new Uint8Array(want);
  const reader = (await entryStream(file, e)).getReader();
  let pos = 0;
  while (pos < want) {
    const { done, value } = await reader.read();
    if (done) break;
    const part = value.subarray(0, want - pos);
    out.set(part, pos);
    pos += part.length;
  }
  reader.cancel().catch(() => {});
  return out.subarray(0, pos);
}

/** 큰 배열을 통째로 복사하지 않고 1MB씩 흘려보낸다. */
function slices(chunks) {
  const STEP = 1 << 20;
  let i = 0, pos = 0;
  return new ReadableStream({
    pull(ctl) {
      while (i < chunks.length && pos >= chunks[i].length) { i++; pos = 0; }
      if (i >= chunks.length) return ctl.close();
      ctl.enqueue(chunks[i].slice(pos, pos + STEP));
      pos += STEP;
    },
  });
}

const NOW_DATE = ((2026 - 1980) << 9) | (1 << 5) | 1;

export class ZipBuilder {
  constructor() { this.parts = []; this.cd = []; this.pos = 0; this.names = new Set(); }

  #claim(name) {
    if (this.names.has(name)) throw new Error("중복된 항목: " + name);
    this.names.add(name);
  }

  /** 원본 항목을 압축된 그대로 복사한다. 유닉스 권한이 없으면 mode로 채운다. */
  copy(file, e, mode) {
    this.#claim(e.name);
    const span = file.slice(e.offset, e.spanEnd);
    const r = e.raw.slice(), rv = new DataView(r.buffer);
    rv.setUint32(42, this.pos, true);
    if (!(e.extAttr >>> 16)) {
      rv.setUint32(38, ((mode << 16) | (e.extAttr & 0xffff)) >>> 0, true);
      rv.setUint8(5, 3); // 만든 시스템 = Unix
    }
    this.parts.push(span);
    this.cd.push(r);
    this.pos += span.size;
  }

  /** 새 항목. data는 Uint8Array 또는 그 배열(이어 붙인 것이 파일 내용). */
  async add(name, data, mode, { compress = false, time = 0, date = NOW_DATE } = {}) {
    this.#claim(name);
    const chunks = Array.isArray(data) ? data : [data];
    let crc = 0, usize = 0;
    for (const c of chunks) { crc = crc32(c, crc); usize += c.length; }
    let body = null, method = 0;
    if (compress && usize && typeof CompressionStream !== "undefined") {
      const z = await new Response(slices(chunks).pipeThrough(new CompressionStream("deflate-raw"))).blob().catch(() => {
        throw new GuidedError("브라우저의 메모리나 저장 공간이 부족합니다. 다른 탭을 닫고 새로고침한 뒤 다시 시도하세요.");
      });
      if (z.size < usize) { body = z; method = 8; }
    }
    body ??= new Blob(chunks);
    const n = enc.encode(name);
    const h = new Uint8Array(30 + n.length), v = new DataView(h.buffer);
    v.setUint32(0, 0x04034b50, true); v.setUint16(4, 20, true); v.setUint16(6, 0x800, true); v.setUint16(8, method, true);
    v.setUint16(10, time, true); v.setUint16(12, date, true); v.setUint32(14, crc, true);
    v.setUint32(18, body.size, true); v.setUint32(22, usize, true); v.setUint16(26, n.length, true);
    h.set(n, 30);
    const r = new Uint8Array(46 + n.length), w = new DataView(r.buffer);
    w.setUint32(0, 0x02014b50, true); w.setUint16(4, 0x0314, true); w.setUint16(6, 20, true); w.setUint16(8, 0x800, true);
    w.setUint16(10, method, true); w.setUint16(12, time, true); w.setUint16(14, date, true); w.setUint32(16, crc, true);
    w.setUint32(20, body.size, true); w.setUint32(24, usize, true); w.setUint16(28, n.length, true);
    w.setUint32(38, (mode << 16) >>> 0, true); w.setUint32(42, this.pos, true);
    r.set(n, 46);
    this.parts.push(h, body);
    this.cd.push(r);
    this.pos += h.length + body.size;
  }

  finish() {
    const cdSize = this.cd.reduce((s, r) => s + r.length, 0);
    if (this.pos + cdSize > 0xffffffff || this.cd.length >= 0xffff) throw new Error("결과 파일이 4GB를 넘습니다.");
    const eocd = new Uint8Array(22), ev = new DataView(eocd.buffer);
    ev.setUint32(0, 0x06054b50, true);
    ev.setUint16(8, this.cd.length, true); ev.setUint16(10, this.cd.length, true);
    ev.setUint32(12, cdSize, true); ev.setUint32(16, this.pos, true);
    return new Blob([...this.parts, ...this.cd, eocd], { type: "application/octet-stream" });
  }
}

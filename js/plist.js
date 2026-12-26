// Info.plist 읽기(XML·바이너리)와 쓰기(XML).
// dict → Map, array → Array, string → string, bool → boolean, 그 밖의 값은 {tag, text}로 원문을 보존한다.
import { view } from "./macho.js";

const dec = new TextDecoder();
const ENTITIES = { amp: "&", lt: "<", gt: ">", quot: '"', apos: "'" };
const unescape = s => s.replace(/&(#x?[0-9a-f]+|\w+);/gi, (all, e) => {
  if (e[0] === "#") return String.fromCodePoint(/^#x/i.test(e) ? parseInt(e.slice(2), 16) : parseInt(e.slice(1), 10));
  if (!(e in ENTITIES)) throw new Error("Info.plist의 문자 표현을 해석할 수 없습니다: " + all);
  return ENTITIES[e];
});
const escape = s => s.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;");

function parseXml(text) {
  const re = /<!--[\s\S]*?-->|<\?[\s\S]*?\?>|<!DOCTYPE[^>]*>|<(\/?)([a-z]+)[^>]*?(\/?)>/gi;
  const bad = () => { throw new Error("Info.plist 형식이 올바르지 않습니다."); };
  let m, root;
  const stack = []; // {tag, value, key}
  const put = value => {
    const top = stack[stack.length - 1];
    if (!top || top.tag === "plist") root = value;
    else if (top.tag === "array") top.value.push(value);
    else if (top.tag === "dict" && top.key !== null) { top.value.set(top.key, value); top.key = null; }
    else bad();
  };
  while ((m = re.exec(text))) {
    const [, close, tag, empty] = m;
    if (!tag) continue;
    if (tag === "plist") { if (close) break; stack.push({ tag }); continue; }
    if (tag === "dict" || tag === "array") {
      const value = tag === "dict" ? new Map() : [];
      if (empty) put(value);
      else if (!close) stack.push({ tag, value, key: null });
      else { const top = stack.pop(); if (top?.tag !== tag) bad(); put(top.value); }
      continue;
    }
    if (close) bad();
    if (tag === "true" || tag === "false") {
      if (!empty) re.lastIndex = text.indexOf(">", re.lastIndex) + 1;
      put(tag === "true");
      continue;
    }
    let body = "";
    if (!empty) {
      const end = text.indexOf("</" + tag, re.lastIndex);
      if (end < 0) bad();
      body = text.slice(re.lastIndex, end);
      if (body.includes("<")) bad();
      body = unescape(body);
      re.lastIndex = text.indexOf(">", end) + 1;
    }
    if (tag === "key") { const top = stack[stack.length - 1]; if (top?.tag !== "dict") bad(); top.key = body; }
    else if (tag === "string") put(body);
    else if (["integer", "real", "date", "data"].includes(tag)) put({ tag, text: body });
    else bad();
  }
  if (!root) bad();
  return root;
}

function parseBinary(u8) {
  const v = view(u8), t = u8.length - 32;
  const uint = (o, n) => { let r = 0; for (let i = 0; i < n; i++) r = r * 256 + u8[o + i]; return r; }; // 빅엔디언
  const offSize = u8[t + 6], refSize = u8[t + 7], count = uint(t + 8, 8), top = uint(t + 16, 8), table = uint(t + 24, 8);
  const read = (ref, depth) => {
    if (ref >= count || depth > 64) throw new Error("Info.plist 형식이 올바르지 않습니다.");
    let o = uint(table + ref * offSize, offSize);
    const kind = u8[o] >> 4, low = u8[o] & 15;
    o++;
    if (kind === 0) {
      if (low === 8) return false;
      if (low === 9) return true;
    }
    if (kind === 1) {
      const n = 1 << low;
      let r = 0n;
      for (let i = 0; i < n; i++) r = (r << 8n) | BigInt(u8[o + i]);
      return { tag: "integer", text: String(n >= 8 ? BigInt.asIntN(n * 8, r) : r) };
    }
    if (kind === 2) return { tag: "real", text: String(low === 2 ? v.getFloat32(o) : v.getFloat64(o)) };
    if (kind === 3) return { tag: "date", text: new Date((v.getFloat64(o) + 978307200) * 1000).toISOString().replace(/\.\d+Z$/, "Z") };
    let n = low;
    if (low === 15) { const s = 1 << (u8[o] & 15); n = uint(o + 1, s); o += 1 + s; }
    switch (kind) {
      case 4: { let s = ""; for (let i = 0; i < n; i++) s += String.fromCharCode(u8[o + i]); return { tag: "data", text: btoa(s) }; }
      case 5: return dec.decode(u8.subarray(o, o + n));
      case 6: { let s = ""; for (let i = 0; i < n; i++) s += String.fromCharCode(v.getUint16(o + i * 2)); return s; }
      case 10: return Array.from({ length: n }, (_, i) => read(uint(o + i * refSize, refSize), depth + 1));
      case 13: return new Map(Array.from({ length: n }, (_, i) =>
        [read(uint(o + i * refSize, refSize), depth + 1), read(uint(o + (n + i) * refSize, refSize), depth + 1)]));
    }
    throw new Error("Info.plist에 지원하지 않는 값이 있습니다.");
  };
  return read(top, 0);
}

export function parsePlist(u8) {
  const root = dec.decode(u8.subarray(0, 8)) === "bplist00" ? parseBinary(u8) : parseXml(dec.decode(u8));
  if (!(root instanceof Map)) throw new Error("Info.plist 형식이 올바르지 않습니다.");
  return root;
}

export function serializePlist(root) {
  const out = ['<?xml version="1.0" encoding="UTF-8"?>',
    '<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">', '<plist version="1.0">'];
  const write = (x, pad) => {
    if (x instanceof Map) {
      out.push(pad + "<dict>");
      for (const [k, val] of x) { out.push(`${pad}\t<key>${escape(k)}</key>`); write(val, pad + "\t"); }
      out.push(pad + "</dict>");
    } else if (Array.isArray(x)) {
      out.push(pad + "<array>");
      for (const val of x) write(val, pad + "\t");
      out.push(pad + "</array>");
    } else if (typeof x === "boolean") out.push(`${pad}<${x}/>`);
    else if (typeof x === "string") out.push(`${pad}<string>${escape(x)}</string>`);
    else out.push(`${pad}<${x.tag}>${escape(x.text)}</${x.tag}>`);
  };
  write(root, "");
  out.push("</plist>", "");
  return new TextEncoder().encode(out.join("\n"));
}

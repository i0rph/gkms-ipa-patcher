// iOS에서는 실행 중에 코드를 고칠 수 없으므로, 후킹 지점을 미리 심고 표로 어댑터(GKStaticHooks)에 넘긴다.
//
// __LINKEDIT 앞에 여섯 페이지를 끼운다.
//   __GK_TEXT (r-x, 4페이지) 후킹마다 0xC0바이트:
//       +0x00  슬롯을 읽어 값이 있으면 그 주소로 점프, 없으면 +0x20으로
//       +0x20  덮어쓴 원래 명령 + 원래 함수의 나머지로 점프  ← 플러그인이 "원본 호출"에 쓰는 주소
//   __GK_DATA (rw-, 2페이지)
//       +0x0000  "GKHOOK1\0", u32 버전=1, u32 개수, {u64 원래 주소, u64 원본 호출 주소, u64 슬롯 주소}[]
//       +0x1000  슬롯 u64[] (어댑터가 실행 중에 채움)
//       +0x2000  "GKLIVE1\0", u32 0, u32 2, f32 라이브 화면비[2] (GKMacFix가 라이브를 시작할 때마다 채움)
//       +0x3000  "GKTWK1\0\0", u32 개수, u32 0, {u64 번호, u64 원래 주소, u64 원본 호출 주소, u64 슬롯 주소}[] (GKMacFix가 읽음)
//                함수가 아니라 부르는 한 곳만 바꾼 것(call)은 원래 주소가 그 자리이고, 원본 호출 주소가 불리던 함수다.
//                슬롯 주소가 0이면 심지 않고 알려만 주는 값이다(부르기만 할 함수의 주소나 필드의 자리).
//       +0x5000  "GKEXT1\0\0", u32 개수, u32 0, {u64 0, u64 원래 주소, u64 원본 호출 주소, u64 슬롯 주소}[] (GKExtras가 읽음)
import { adrp, addImm, BLR_X17, BR_X17, branchTarget, inBranchRange, jump, ldrW, relocate } from "./arm64.js";
import { alignUp, LC, PAGE, setU64, u64, view } from "./macho.js";

const TEXT_SIZE = PAGE * 4, DATA_SIZE = PAGE * 2, INSERT = TEXT_SIZE + DATA_SIZE, STUB = 0xc0, MAX_HOOKS = Math.floor(TEXT_SIZE / STUB);
const SLOTS = 0x1000, ASPECT = 0x2000, TWEAKS = 0x3000, EXTRAS = 0x5000;
const MAX_LIST = 255, MAX_EXTRAS = 383; // 표에 들어가는 개수
const ASPECT_WORDS = [0x3fe38e3b /* 16:9 */, 0x40166666 /* 2.35:1 */];
const enc = new TextEncoder();

function writeWords(u8, off, words) {
  const v = view(u8);
  words.forEach((w, i) => v.setUint32(off + i * 4, w, true));
}

function segmentCommand(name, vmaddr, fileoff, size, prot) {
  const c = new Uint8Array(72), v = view(c);
  v.setUint32(0, LC.SEGMENT_64, true); v.setUint32(4, 72, true);
  c.set(enc.encode(name), 8);
  setU64(v, 24, vmaddr); setU64(v, 32, size); setU64(v, 40, fileoff); setU64(v, 48, size);
  v.setUint32(56, prot, true); v.setUint32(60, prot, true);
  return c;
}

// 로드 명령마다 __LINKEDIT 파일 오프셋이 들어 있는 자리
const LINKEDIT_FIELDS = new Map([
  [LC.SYMTAB, [8, 16]],
  [LC.DYSYMTAB, [32, 40, 48, 56, 64, 72]],
  [LC.DYLD_INFO, [8, 16, 24, 32, 40]], [LC.DYLD_INFO_ONLY, [8, 16, 24, 32, 40]],
  ...[LC.CODE_SIGNATURE, LC.SEGMENT_SPLIT_INFO, LC.FUNCTION_STARTS, LC.DATA_IN_CODE, LC.DYLIB_CODE_SIGN_DRS,
    LC.LINKER_OPTIMIZATION_HINT, LC.DYLD_EXPORTS_TRIE, LC.DYLD_CHAINED_FIXUPS].map(c => [c, [8]]),
]);

/** 체인드 픽스업의 세그먼트 목록에 새 세그먼트 두 칸(픽스업 없음)을 추가한 사본. */
function widenFixups(old) {
  const ov = view(old), starts = ov.getUint32(4, true), count = ov.getUint32(starts, true), listEnd = starts + 4 + count * 4;
  if (listEnd > old.length) throw new Error("픽스업 표가 올바르지 않습니다.");
  if (ov.getUint32(listEnd - 4, true)) throw new Error("__LINKEDIT에 예상치 못한 픽스업이 있습니다.");
  const out = new Uint8Array(old.length + 8), v = view(out);
  out.set(old.subarray(0, listEnd));
  out.set(old.subarray(listEnd), listEnd + 8);
  v.setUint32(starts, count + 2, true);
  for (let i = 0; i < count; i++) {
    const o = starts + 4 + i * 4, n = v.getUint32(o, true);
    if (n) v.setUint32(o, n + 8, true);
  }
  for (const h of [8, 12]) { // imports_offset, symbols_offset
    const n = v.getUint32(h, true);
    if (n >= listEnd) v.setUint32(h, n + 8, true);
  }
  return out;
}

/**
 * macho(UnityFramework)에 후킹을 심는다. 원본 버퍼는 제자리에서 바뀐다.
 * @param opts.tweaks [{id, addr, plain, aspect, call}] 어댑터 대신 GKMacFix가 쓰는 후킹. 심을 수 없는 것은 건너뛴다. plain이면 심지 않고 표에만 적는다.
 *   call이 있으면 addr 함수 안에서 call 함수를 부르는 한 곳만 바꾼다.
 *   aspect면 그 함수 안의 라이브 화면비 상수도 표에서 읽게 바꾼다. 상수를 찾지 못하면 aspect인 것은 모두 뺀다.
 * @param opts.extras [주소] GKExtras가 쓰는 후킹. 심을 수 없거나 이미 심은 자리는 건너뛴다.
 * @returns {{sites, tweaks, extras, parts: Uint8Array[]}} tweaks와 extras는 실제로 심은 것, parts를 이어 붙인 것이 새 파일 내용
 */
export function installHooks(macho, addrs, { tweaks = [], extras = [] } = {}) {
  if (macho.segments().some(s => s.name.startsWith("__GK"))) throw new Error("이미 패치된 게임입니다.");
  const planted = tweaks.filter(t => !t.plain);
  if (addrs.length + planted.length + extras.length > MAX_HOOKS || tweaks.length > MAX_LIST || extras.length > MAX_EXTRAS) throw new Error("후킹 수가 너무 많습니다.");
  const live = tweaks.filter(t => t.aspect).map(t => t.addr);
  const ends = macho.functionEnds([...addrs, ...live, ...planted.map(t => t.addr), ...extras]);
  let aspects = live.map(a => findAspectLoads(macho, a, ends.get(a)));
  aspects = aspects.every(a => a.length) ? aspects.flat() : [];
  macho.stripSignature();
  const le = macho.segment("__LINKEDIT");
  if (le.vmaddr % PAGE || le.fileoff % PAGE) throw new Error("__LINKEDIT 정렬이 올바르지 않습니다.");
  const text = new Uint8Array(TEXT_SIZE), data = new Uint8Array(DATA_SIZE), dv = view(data);
  const dataAddr = le.vmaddr + TEXT_SIZE;

  const all = [];
  const install = site => {
    const i = all.length;
    const stub = le.vmaddr + i * STUB, original = stub + 0x20, slot = dataAddr + SLOTS + i * 8;
    const size = inBranchRange(site, stub) ? 4 : 12;
    if (all.some(s => site < s.site + s.size && s.site < site + size)) throw new Error("후킹 지점이 서로 겹칩니다: 0x" + site.toString(16));
    if (site + size > ends.get(site)) throw new Error(`후킹할 함수가 너무 짧아 옆 함수를 덮어쓰게 됩니다: 0x${site.toString(16)}`);

    const moved = [], off = macho.offset(site);
    for (let k = 0; k < size; k += 4) moved.push(...relocate(macho.v.getUint32(off + k, true), site + k, original + moved.length * 4));
    moved.push(...jump(original + moved.length * 4, site + size));
    if (moved.length * 4 > STUB - 0x20 - 0x20) throw new Error("옮긴 코드가 너무 깁니다.");
    const entry = jump(site, stub);
    if (entry.length * 4 !== size) throw new Error("진입 코드 크기가 맞지 않습니다.");
    // 여기까지 예외가 없어야 쓰기 시작한다.
    writeWords(text, i * STUB, [
      adrp(17, stub, slot), addImm(17, 17, slot % 0x1000),
      0xf9400231, // ldr x17, [x17]
      0xb40000b1, // cbz x17, +0x14 (= original)
      BR_X17,
    ]);
    writeWords(text, i * STUB + 0x20, moved);
    writeWords(macho.u8, off, entry);
    all.push({ site, original, slot, size });
    return all[i];
  };
  // 슬롯을 읽어 값이 있으면 그 함수를, 없으면 원래 함수를 부르고 돌아간다. BL은 여기까지 닿지 않으므로 앞뒤 명령까지 셋을 옮긴다.
  const redirect = ({ addr, call }) => {
    const end = ends.get(addr), word = a => macho.v.getUint32(macho.offset(a), true), calls = [], targets = new Set();
    for (let a = addr; a < end; a += 4) {
      const to = branchTarget(word(a), a);
      if (word(a) >>> 26 === 0x25) { if (to === call) calls.push(a); } else if (to !== null) targets.add(to);
    }
    if (calls.length !== 1) throw new Error("바꿀 호출이 하나가 아닙니다.");
    const site = calls[0] - 4;
    if (site < addr || site + 12 > end || targets.has(site + 4) || targets.has(site + 8)) throw new Error("호출 앞뒤의 명령을 옮길 수 없습니다.");
    if (all.some(s => site < s.site + s.size && s.site < site + 12)) throw new Error("후킹 지점이 서로 겹칩니다.");
    const i = all.length, stub = le.vmaddr + i * STUB, slot = dataAddr + SLOTS + i * 8, words = [];
    const pc = () => stub + words.length * 4;
    words.push(...relocate(word(site), site, pc()));
    words.push(adrp(17, pc(), slot)); words.push(addImm(17, 17, slot % 0x1000), 0xf9400231 /* ldr x17, [x17] */, 0xb5000071 /* cbnz x17, +0xc */);
    words.push(adrp(17, pc(), call)); words.push(addImm(17, 17, call % 0x1000), BLR_X17);
    words.push(...relocate(word(site + 8), site + 8, pc()));
    words.push(...jump(pc(), site + 12));
    if (words.length * 4 > STUB) throw new Error("옮긴 코드가 너무 깁니다.");
    const entry = [adrp(17, site, stub), addImm(17, 17, stub % 0x1000), BR_X17];
    writeWords(text, i * STUB, words);
    writeWords(macho.u8, macho.offset(site), entry);
    all.push({ site, original: call, slot, size: 12 });
    return all[i];
  };
  const sites = addrs.map(install);
  let hooked = tweaks.filter(t => !t.aspect || aspects.length).flatMap(t => { if (t.plain) return [{ id: t.id, site: t.addr, original: t.addr, slot: 0 }]; try { return [{ id: t.id, ...(t.call ? redirect(t) : install(t.addr)) }]; } catch { return []; } });
  const extra = extras.flatMap(addr => { try { return [install(addr)]; } catch { return []; } });
  if (aspects.some(a => all.some(s => a.addr < s.site + s.size && s.site < a.addr + 8))) {
    aspects = [];
    hooked = hooked.filter(h => !live.includes(h.site)); // 심어 둔 것은 슬롯이 비어 있어 원래대로 동작한다
  }

  data.set(enc.encode("GKHOOK1"), 0);
  dv.setUint32(8, 1, true); dv.setUint32(12, sites.length, true);
  sites.forEach((s, i) => { setU64(dv, 16 + i * 24, s.site); setU64(dv, 24 + i * 24, s.original); setU64(dv, 32 + i * 24, s.slot); });

  data.set(enc.encode("GKTWK1"), TWEAKS);
  dv.setUint32(TWEAKS + 8, hooked.length, true);
  hooked.forEach((t, i) => [t.id, t.site, t.original, t.slot].forEach((n, k) => setU64(dv, TWEAKS + 16 + i * 32 + k * 8, n)));

  data.set(enc.encode("GKEXT1"), EXTRAS);
  dv.setUint32(EXTRAS + 8, extra.length, true);
  extra.forEach((t, i) => [t.site, t.original, t.slot].forEach((n, k) => setU64(dv, EXTRAS + 24 + i * 32 + k * 8, n)));

  if (aspects.length) {
    data.set(enc.encode("GKLIVE1"), ASPECT); // Localify 어댑터가 쓰는 이름(GKASPC2)이면 앱을 켤 때 어댑터가 값을 바꿔 버린다
    writeWords(data, ASPECT + 8, [0, ASPECT_WORDS.length, ...ASPECT_WORDS]);
    for (const a of aspects) {
      const word = dataAddr + ASPECT + 16 + a.index * 4;
      writeWords(macho.u8, macho.offset(a.addr), [adrp(a.reg, a.addr, word), ldrW(a.reg, a.reg, word % 0x1000)]);
    }
  }

  const cmds = [];
  for (const c of macho.commands()) {
    const raw = macho.command(c), v = view(raw);
    if (c.off === le.off) {
      cmds.push(segmentCommand("__GK_TEXT", le.vmaddr, le.fileoff, TEXT_SIZE, 5), segmentCommand("__GK_DATA", dataAddr, le.fileoff + TEXT_SIZE, DATA_SIZE, 3));
      setU64(v, 24, le.vmaddr + INSERT);
      setU64(v, 40, le.fileoff + INSERT);
    }
    for (const f of LINKEDIT_FIELDS.get(c.cmd) ?? []) {
      const n = v.getUint32(f, true);
      if (!n) continue;
      if (n < le.fileoff) throw new Error("__LINKEDIT 오프셋이 올바르지 않습니다.");
      v.setUint32(f, n + INSERT, true);
    }
    cmds.push(raw);
  }

  const head = macho.u8.subarray(0, le.fileoff), tail = macho.u8.subarray(le.fileoff);
  const parts = [head, text, data, tail];
  let size = macho.u8.length + INSERT;
  for (const raw of cmds) {
    const v = view(raw);
    if (v.getUint32(0, true) !== LC.DYLD_CHAINED_FIXUPS) continue;
    const old = v.getUint32(8, true) - INSERT;
    const table = widenFixups(macho.u8.subarray(old, old + v.getUint32(12, true)));
    const at = alignUp(size, 8);
    parts.push(new Uint8Array(at - size), table);
    v.setUint32(8, at, true); v.setUint32(12, table.length, true);
    size = at + table.length;
  }
  for (const raw of cmds) {
    const v = view(raw);
    if (v.getUint32(0, true) !== LC.SEGMENT_64 || u64(v, 40) !== le.fileoff + INSERT) continue;
    setU64(v, 48, size - le.fileoff - INSERT);
    setU64(v, 32, alignUp(size - le.fileoff - INSERT, PAGE));
  }
  macho.replaceCommands(cmds);
  return { sites, tweaks: hooked, extras: extra, aspects, parts: parts.filter(p => p.length) };
}

/** 16:9와 2.35:1 상수를 레지스터에 넣는 MOVZ/MOVK 쌍을 찾는다. 두 상수가 짝이 맞지 않으면 아는 코드가 아니므로 빈 목록. */
function findAspectLoads(macho, start, end) {
  const out = [];
  for (let a = start; a + 8 <= end; a += 4) {
    const o = macho.offset(a), lo = macho.v.getUint32(o, true), hi = macho.v.getUint32(o + 4, true);
    if (lo >>> 21 !== 0x294 || (hi & 0xffe00000) >>> 0 !== 0x72a00000 || (lo & 31) !== (hi & 31)) continue;
    const index = ASPECT_WORDS.indexOf(((((hi >>> 5) & 0xffff) << 16) | ((lo >>> 5) & 0xffff)) >>> 0);
    if (index >= 0) out.push({ addr: a, reg: lo & 31, index });
  }
  const wide = out.filter(s => s.index === 0).length;
  return wide === out.length - wide && out.length <= 4 ? out : [];
}

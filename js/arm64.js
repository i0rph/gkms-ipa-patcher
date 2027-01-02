// 후킹에 필요한 만큼의 arm64 명령 생성·재배치.
const RANGE = 0x8000000; // B 명령이 닿는 거리(±128MB)
const pageOf = a => Math.floor(a / 0x1000);

export const inBranchRange = (from, to) => to - from >= -RANGE && to - from < RANGE;

export function adrp(rd, pc, dest) {
  const pages = pageOf(dest) - pageOf(pc);
  if (pages < -0x100000 || pages >= 0x100000) throw new Error("ADRP 범위를 벗어났습니다.");
  return (0x90000000 | ((pages & 3) << 29) | (((pages >> 2) & 0x7ffff) << 5) | rd) >>> 0;
}
export const addImm = (rd, rn, imm) => (0x91000000 | ((imm & 0xfff) << 10) | (rn << 5) | rd) >>> 0;
/** LDR Wt, [Xn, #imm] (imm은 4의 배수) */
export const ldrW = (rt, rn, imm) => (0xb9400000 | (((imm & 0xfff) >> 2) << 10) | (rn << 5) | rt) >>> 0;
export const BR_X17 = 0xd61f0220, BLR_X17 = 0xd63f0220, NOP = 0xd503201f;

/** pc에서 dest로 가는 점프. 가까우면 B 하나, 멀면 X17을 거치는 세 명령. */
export function jump(pc, dest) {
  if (inBranchRange(pc, dest)) {
    if ((dest - pc) % 4) throw new Error("분기 주소가 정렬되지 않았습니다.");
    return [(0x14000000 | (((dest - pc) / 4) & 0x3ffffff)) >>> 0];
  }
  return [adrp(17, pc, dest), addImm(17, 17, dest % 0x1000), BR_X17];
}

const signed = (n, bits) => (n << (32 - bits)) >> (32 - bits);

/** pc에 있는 분기 명령이 가리키는 주소. 분기가 아니거나 레지스터로 가는 분기면 null. */
export function branchTarget(insn, pc) {
  if ((insn & 0x7c000000) === 0x14000000) return pc + signed(insn & 0x3ffffff, 26) * 4; // B / BL
  if ((insn & 0xff000000) >>> 0 === 0x54000000 || (insn & 0x7e000000) === 0x34000000) return pc + signed((insn >>> 5) & 0x7ffff, 19) * 4; // B.cond / CBZ
  if ((insn & 0x7e000000) === 0x36000000) return pc + signed((insn >>> 5) & 0x3fff, 14) * 4; // TBZ
  return null;
}

const HINTS = new Set([NOP, 0xd503233f /* paciasp */, 0xd503237f /* pacibsp */, 0xd503245f /* bti c */]);

/** pc에 있던 명령을 newPc로 옮겼을 때 같은 뜻이 되는 명령들. 옮길 수 없으면 예외. */
export function relocate(insn, pc, newPc) {
  const bad = why => { throw new Error(`옮길 수 없는 명령(${why}): 0x${insn.toString(16)} @ 0x${pc.toString(16)}`); };
  const rd = insn & 31;
  const imm21 = signed((((insn >>> 5) & 0x7ffff) << 2) | ((insn >>> 29) & 3), 21);

  if ((insn & 0x9f000000) >>> 0 === 0x10000000) { // ADR
    const dest = pc + imm21;
    return [adrp(rd, newPc, dest), addImm(rd, rd, dest % 0x1000)];
  }
  if ((insn & 0x9f000000) >>> 0 === 0x90000000) return [adrp(rd, newPc, (pageOf(pc) + imm21) * 0x1000)]; // ADRP
  if ((insn & 0x7c000000) === 0x14000000) { // B / BL
    if (insn >>> 31) bad("BL");
    return jump(newPc, pc + signed(insn & 0x3ffffff, 26) * 4);
  }
  const bcond = (insn & 0xff000010) >>> 0 === 0x54000000, tb = (insn & 0x7e000000) === 0x36000000, cb = (insn & 0x7e000000) === 0x34000000;
  if (bcond || tb || cb) {
    if (bcond && (insn & 14) === 14) bad("B.AL");
    // 조건을 뒤집어 긴 점프를 건너뛰게 한다.
    const bits = tb ? 14 : 19, mask = (1 << bits) - 1;
    const far = jump(newPc + 4, pc + signed((insn >>> 5) & mask, bits) * 4);
    const flipped = (insn & ~(mask << 5)) ^ (bcond ? 1 : 0x1000000);
    return [(flipped | ((far.length + 1) << 5)) >>> 0, ...far];
  }
  if ((insn & 0x3b000000) === 0x18000000) bad("리터럴 로드");
  if (insn >>> 25 === 0x6b) bad("간접 분기");
  const movable = (insn & 0x18000000) === 0x08000000 || (insn & 0x14000000) === 0x10000000 || (insn & 0x1c000000) === 0x1c000000;
  if (!movable && !HINTS.has(insn)) bad("미지원");
  return [insn];
}

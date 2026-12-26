// 후킹 대상이 될 함수들. 첫 명령이 서로 다른 재배치 규칙을 타도록 골랐다.
.section __TEXT,__text,regular,pure_instructions
.p2align 2
.globl _far_adrp, _far_cmp, _far_cbz, _far_adr, _near_stp, _near_adrp, _near_adr, _near_cbz, _near_tbnz, _near_b, _near_pac, _aspect

// __LINKEDIT까지 128MB가 넘어 12바이트(3명령)를 덮어쓰는 함수들
_far_adrp:
  adrp x8, _value@PAGE
  add x8, x8, _value@PAGEOFF
  ldr x8, [x8]
  add x0, x0, x8
  ret
_far_cmp:
  cmp x0, #5
  b.eq 1f
  b.gt 2f
  mov x0, #100
  ret
1: mov x0, #200
  ret
2: mov x0, #300
  ret
_far_cbz:
  cbz x0, 1f
  tbnz w0, #0, 2f
  tbz w0, #1, 3f
  mov x0, #11
  ret
1: mov x0, #12
  ret
2: mov x0, #13
  ret
3: mov x0, #14
  ret
_far_adr:
  adr x9, 1f
  ldr w9, [x9]
  add x0, x0, w9, uxtw
  ret
1: .long 4242

_padding: .space 0x8800000

_near_stp:
  stp x29, x30, [sp, #-16]!
  mov x29, sp
  bl _far_adrp_veneer
  ldp x29, x30, [sp], #16
  add x0, x0, #1
  ret
_far_adrp_veneer:
  add x0, x0, #70
  ret
_near_adrp:
  adrp x8, _value@PAGE
  ldr x8, [x8, _value@PAGEOFF]
  sub x0, x8, x0
  ret
_near_adr:
  adr x9, 1f
  ldr w9, [x9]
  add x0, x0, w9, uxtw
  ret
1: .long 777
_near_cbz:
  cbz x0, 1f
  mov x0, #21
  ret
1: mov x0, #22
  ret
_near_tbnz:
  tbnz w0, #0, 1f
  mov x0, #31
  ret
1: mov x0, #32
  ret
_near_b:
  b 1f
  nop
1: add x0, x0, #41
  ret
_near_pac:
  paciasp
  add x0, x0, #51
  autiasp
  ret
_aspect:
  cbz x0, 1f
  movz w3, #0x6666
  movk w3, #0x4016, lsl #16
  mov w0, w3
  ret
1: movz w8, #0x8e3b
  movk w8, #0x3fe3, lsl #16
  mov w0, w8
  ret

.section __DATA,__data
.p2align 3
_value: .quad 9000
_pointer: .quad _value
.subsections_via_symbols

// 후킹 대상이 될 함수들. 첫 명령이 서로 다른 재배치 규칙을 타도록 골랐다.
.section __TEXT,__text,regular,pure_instructions
.p2align 2
.globl _far_adrp, _far_cmp, _far_cbz, _far_adr, _near_stp, _near_adrp, _near_adr, _near_cbz, _near_tbnz, _near_b, _near_pac, _aspect, _aspect_camera, _screen, _screen_width, _screen_height, _tweak_near, _tweak_short, _caller, _caller_twice, _caller_jump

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
_tweak_near:
  cbz x0, 1f
  add x0, x0, #61
  ret
1: mov x0, #62
  ret
// 다른 함수를 부르는 한 곳만 바꿀 수 있어야 한다
_caller:
  stp x20, x30, [sp, #-0x10]!
  mov x20, x0
  mov x0, #7
  bl _tweak_near
  mov x8, x0
  add x0, x8, x20
  ldp x20, x30, [sp], #0x10
  ret
// 부르는 곳이 둘이거나, 바로 뒤로 뛰어드는 분기가 있으면 바꾸지 않는다
_caller_twice:
  stp x20, x30, [sp, #-0x10]!
  bl _tweak_near
  bl _tweak_near
  ldp x20, x30, [sp], #0x10
  ret
_caller_jump:
  stp x20, x30, [sp, #-0x10]!
  cbz x0, 1f
  mov x0, #7
  bl _tweak_near
1: add x0, x0, #1
  ldp x20, x30, [sp], #0x10
  ret
// 명령이 하나뿐이고 바로 돌아가는 함수라 후킹할 수 없다
_tweak_short:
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
// 게임의 SetVLCameraAspectRatio처럼 둘 중 하나를 고른다
_aspect_camera:
  cmp w0, #0
  movz w8, #0x6666
  movk w8, #0x4016, lsl #16
  movz w9, #0x8e3b
  movk w9, #0x3fe3, lsl #16
  csel w0, w9, w8, eq
  ret
_screen_width:
  adrp x8, _screen@PAGE
  ldr w0, [x8, _screen@PAGEOFF]
  ret
_screen_height:
  adrp x8, _screen@PAGE
  add x8, x8, _screen@PAGEOFF
  ldr w0, [x8, #4]
  ret

.section __DATA,__data
.p2align 3
_value: .quad 9000
_pointer: .quad _value
_screen: .long 0, 0
.subsections_via_symbols

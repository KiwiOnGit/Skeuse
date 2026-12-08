.text
.globl caveA
caveA:
    str   x28, [sp, #144]
    ldr   x8, [x23, #8]
    str   x8, [sp, #128]
x_retA_1:
    b     .
.p2align 2
.org 0x20
caveB:
    tbz   w3, #14, orig_tail
    ldr   x9, [sp, #112]
    ldr   x10, [sp, #128]
    add   x10, x10, #0xfff
    and   x10, x10, #0xfffffffffffff000
    cbz   x10, orig_tail
    add   x11, x9, x10
    orr   x12, x9, x11
    tst   x12, #0x3fff
    b.eq  orig_tail
    tst   x9, #0xfff
    b.ne  orig_tail
    // frame: [0]=stack args, 0x10..0x48 saved x0-x7, 0x50 a, 0x58 e, 0x60 trunc, 0x68 off0, 0x70 tmpaddr, 0x80.. x19-x24, 0xb0 fp/lr
    sub   sp, sp, #0xc0
    stp   x19, x20, [sp, #0x80]
    stp   x21, x22, [sp, #0x90]
    stp   x23, x24, [sp, #0xa0]
    stp   x29, x30, [sp, #0xb0]
    add   x29, sp, #0xb0
    stp   x0, x1, [sp, #0x10]
    stp   x2, x3, [sp, #0x20]
    stp   x4, x5, [sp, #0x30]
    stp   x6, x7, [sp, #0x40]
    ldr   x12, [x1]
    str   x12, [sp, #0x60]
    add   x19, x12, x9            // a
    add   x20, x19, x10           // e
    stp   x19, x20, [sp, #0x50]
    add   x13, x5, x9             // off0
    str   x13, [sp, #0x68]
    mov   x23, #0x3fff
    // ---- head ----
    tst   x19, #0x3fff
    b.eq  middle
    add   x21, x19, x23
    and   x21, x21, #0xffffffffffffc000   // round16(a)
    cmp   x21, x20
    csel  x21, x21, x20, ls              // he = min(round16(a), e)
    mov   x0, x19
    sub   x1, x21, x19
    ldr   x2, [sp, #0x68]
    bl    fk
    cbnz  w0, done
middle:
    ldp   x19, x20, [sp, #0x50]
    add   x21, x19, x23
    and   x21, x21, #0xffffffffffffc000   // ms
    and   x22, x20, #0xffffffffffffc000   // me
    cmp   x22, x21
    b.ls  tail
    str   x21, [sp, #0x70]
    ldr   w12, [sp, #0xc0]
    ldr   w13, [sp, #0xc4]
    stp   w12, w13, [sp]
    ldr   x0, [sp, #0x10]
    add   x1, sp, #0x70
    sub   x2, x22, x21
    ldr   x3, [sp, #0x28]
    ldr   x4, [sp, #0x30]
    ldr   x5, [sp, #0x68]
    add   x5, x5, x21
    sub   x5, x5, x19
    ldp   x6, x7, [sp, #0x40]
x_T_2:
    bl    .
    cbnz  w0, done
tail:
    ldp   x19, x20, [sp, #0x50]
    tst   x20, #0x3fff
    b.eq  ok
    and   x22, x20, #0xffffffffffffc000   // ts
    add   x21, x19, x23
    and   x21, x21, #0xffffffffffffc000   // round16(a)
    cmp   x22, x21
    b.lo  ok                             // tail page already covered by the head piece
    mov   x0, x22
    sub   x1, x20, x22
    ldr   x2, [sp, #0x68]
    add   x2, x2, x22
    sub   x2, x2, x19
    bl    fk
    cbnz  w0, done
ok:
    mov   w0, #0
done:
    ldr   x1, [sp, #0x18]
    ldr   x12, [sp, #0x60]
    str   x12, [x1]
    ldp   x19, x20, [sp, #0x80]
    ldp   x21, x22, [sp, #0x90]
    ldp   x23, x24, [sp, #0xa0]
    ldp   x29, x30, [sp, #0xb0]
    add   sp, sp, #0xc0
    ret
orig_tail:
x_T_3:
    b     .
// fk(x0=addr, x1=size, x2=foff): fourk enter; on KERN_NO_SPACE remove that 16K page once, retry.
// x29 still points at caveB's frame (caveB sp = x29 - 0xb0).
fk:
    sub   sp, sp, #0x40
    stp   x19, x20, [sp, #0x10]
    stp   x21, x24, [sp, #0x20]
    stp   x29, x30, [sp, #0x30]
    mov   x19, x0
    mov   x20, x1
    mov   x21, x2
    mov   w24, #0
fk_try:
    sub   x9, x29, #0xb0
    str   x19, [x9, #0x70]
    ldr   w12, [x9, #0xc0]
    ldr   w13, [x9, #0xc4]
    stp   w12, w13, [sp]
    ldr   x0, [x9, #0x10]
    add   x1, x9, #0x70
    mov   x2, x20
    ldr   x3, [x9, #0x28]
    and   x3, x3, #0xffffffffffffbfff
    orr   x3, x3, #4
    ldr   x4, [x9, #0x30]
    mov   x5, x21
    ldp   x6, x7, [x9, #0x40]
x_T_4:
    bl    .
    cbz   w0, fk_out
    cmp   w0, #3
    b.ne  fk_out
    cbnz  w24, fk_out
    mov   w24, #1
    sub   x9, x29, #0xb0
    ldr   x0, [x9, #0x10]
    and   x1, x19, #0xffffffffffffc000
    add   x2, x1, #4, lsl #12
    mov   w3, #0
x_R_5:
    bl    .
    b     fk_try
fk_out:
    ldp   x19, x20, [sp, #0x10]
    ldp   x21, x24, [sp, #0x20]
    ldp   x29, x30, [sp, #0x30]
    add   sp, sp, #0x40
    ret

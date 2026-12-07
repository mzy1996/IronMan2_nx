@ r11 (fp) preservation probe: set a magic in r11, call a normal C function (which must preserve
@ r11 by the ARM ABI), and return what r11 still holds.
    .syntax unified
    .arm
    .text

    .global r11_probe
    .type r11_probe, %function
r11_probe:
    push    {r4-r11, lr}
    ldr     r11, =0x5A5A
    bl      r11_callee_c
    mov     r0, r11
    pop     {r4-r11, pc}

@ VFP callee-saved probe: vpush {d8-d15} around a plain call must leave r11 intact.
    .global vfp_probe_d
    .type vfp_probe_d, %function
vfp_probe_d:
    push    {r4-r11, lr}
    vpush   {d8-d15}
    ldr     r11, =0x1234
    bl      r11_callee_c
    mov     r0, r11
    vpop    {d8-d15}
    pop     {r4-r11, pc}

    .global vfp_probe_s
    .type vfp_probe_s, %function
vfp_probe_s:
    push    {r4-r11, lr}
    vpush   {s16-s31}
    ldr     r11, =0x4321
    bl      r11_callee_c
    mov     r0, r11
    vpop    {s16-s31}
    pop     {r4-r11, pc}

@ VMOV entre un registro ARM y uno single: el numero de registro es (Vn << 1) | N (bit 7), asi que
@ `vmov s12, r0` debe escribir s12. Para exponer un decoder que use Vn a secas (s6) se escribe s6
@ entre la ida y la vuelta: con el decoder equivocado la vuelta lee 0xAA en vez del valor.
    .global vmov_single_probe
    .type vmov_single_probe, %function
vmov_single_probe:
    vmov    s12, r0
    vadd.f32 s6, s6, s6
    vmov    r0, s12
    bx      lr

    .global vmov_single_probe_odd
    .type vmov_single_probe_odd, %function
vmov_single_probe_odd:
    vmov    s7, r0
    vadd.f32 s3, s3, s3
    vmov    r0, s7
    bx      lr

@ MCRR/MRRC round trip: r0:r1 -> d8 -> r0:r1, returning the high word in r0.  d8 is preloaded with
@ 1.0 through the stack (VLDR, already covered) so that an MCRR which does not read the core registers
@ (a no-op) shows up as the preloaded value instead of the argument.
    .global vmov_mcrr_probe
    .type vmov_mcrr_probe, %function
vmov_mcrr_probe:
    push    {r2, r3}
    sub     sp, sp, #8
    ldr     r2, =0x3FF00000   @ 1.0 en el word alto
    mov     r3, #0
    str     r2, [sp, #4]
    str     r3, [sp, #0]
    vldr    d8, [sp]
    add     sp, sp, #8
    pop     {r2, r3}
    vmov    d8, r0, r1
    vmov    r0, r1, d8
    mov     r0, r1
    bx      lr

    .ltorg

@ VLDR con offset NEGATIVO (literal antes de la instruccion).  El bug que causaba el NaN trataba
@ P=1,U=0,W=0 como VLDM decrement-before y cargaba imm8/2 registros, arrasando el banco VFP.
    .global vldr_neg_probe
    .type vldr_neg_probe, %function
vldr_neg_probe:
    push    {r4, lr}
    b       2f
    .balign 8
1:  .word   0x00000000
    .word   0x40000000          @ 2.0
2:  vldr    d0, [pc, #-16]      @ debe cargar el 2.0 de arriba, un solo double
    vmov    r0, s0
    vmov    r1, s1
    add     r0, r0, r1
    pop     {r4, pc}

    .ltorg

@ Semantica basica del corto-vector, sin ambiguedad: con LEN=3 los TRES operandos avanzan.
@ s0..s3 = (1,2,3,4), s8..s11 = (10,20,30,40)
@   vmul s16 = s8*s0 -> (10,40,90,160)
@   vmla s16 += s8*s0 -> (20,80,180,320)
    .global sv_mla_probe
    .type sv_mla_probe, %function
sv_mla_probe:
    push    {r4, r5, lr}
    sub     sp, sp, #48
    mov     r5, r0
    mov     r0, #0
    str     r0, [sp, #32]
    str     r0, [sp, #36]
    str     r0, [sp, #40]
    str     r0, [sp, #44]
    ldr     r0, =0x3F800000
    str     r0, [sp, #0]
    ldr     r0, =0x40000000
    str     r0, [sp, #4]
    ldr     r0, =0x40400000
    str     r0, [sp, #8]
    ldr     r0, =0x40800000
    str     r0, [sp, #12]
    ldr     r0, =0x41200000
    str     r0, [sp, #16]
    ldr     r0, =0x41A00000
    str     r0, [sp, #20]
    ldr     r0, =0x41F00000
    str     r0, [sp, #24]
    ldr     r0, =0x42200000
    str     r0, [sp, #28]
    vldmia  sp, {s0-s7}

    mov     r0, #0x00030000
    vmsr    fpscr, r0
    vmul.f32 s16, s4, s0
    vmla.f32 s16, s4, s0
    mov     r0, #0
    vmsr    fpscr, r0

    vstmia  r5!, {s16-s19}

    add     sp, sp, #48
    pop     {r4, r5, pc}

    .ltorg

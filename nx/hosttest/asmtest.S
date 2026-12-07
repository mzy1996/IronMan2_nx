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

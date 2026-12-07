@ Generic syscall entry: r7 = number, r0..r5 = args, result in r0 (r1 for 64-bit).
@ C prototype: uint32_t nx_sys6(uint32_t n, uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t e, uint32_t f)
@
@ r7 is callee-saved in the ARM ABI but is also the syscall-number register, so it must be preserved
@ across the call (otherwise guest code keeping a value in r7 loses it - this broke newlib's
@ read_file/printf paths in the porting session).
    .syntax unified
    .arm
    .text

    .global nx_sys6
    .type nx_sys6, %function
nx_sys6:
    push    {r4, r5, r7, lr}        @ keeps the incoming stack args at +16..+24
    mov     r7, r0
    mov     r0, r1
    mov     r1, r2
    mov     r2, r3
    ldr     r3, [sp, #16]           @ d
    ldr     r4, [sp, #20]           @ e
    ldr     r5, [sp, #24]           @ f
    svc     #0
    pop     {r4, r5, r7, pc}

    .global nx_sys_time_us
    .type nx_sys_time_us, %function
nx_sys_time_us:
    push    {r4, r7, lr}
    mov     r7, #2                  @ NX_SYS_TIME_US
    svc     #0
    pop     {r4, r7, pc}

    .global nx_sys_exit
    .type nx_sys_exit, %function
nx_sys_exit:
    mov     r7, #0
    svc     #0
1:  b       1b

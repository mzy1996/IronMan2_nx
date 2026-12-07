@ Guest runtime entry point.  The host sets up the arena, SP and the Cpu state, then starts here.
    .syntax unified
    .arm
    .text

    .global _start
    .type _start, %function
_start:
    bl      nx_shim_init
    mov     r0, #0
    mov     r1, #0
    bl      main
    mov     r7, #0                  @ NX_SYS_EXIT
    svc     #0
1:  b       1b

    @ A tiny stack for the dynamic linker-less case; the host installs the real one.
    .section .bss
    .align 4
    .global __shim_stack
__shim_stack:
    .space 4096

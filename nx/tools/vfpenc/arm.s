    .syntax unified
    .arm
    .arch armv6
    .text
    ldrh r0, [r1]
    ldrh r0, [r1, #4]
    ldrh r0, [r1, r2]
    strh r0, [r1], #4
    ldrsb r0, [r1, #1]
    ldrsh r0, [r1, r2]
    ldrd r0, [r1]
    ldrd r0, [r1, #8]
    strd r0, [r1, #-8]!
    swp r0, r2, [r1]
    swpb r0, r2, [r1]
    mrs r0, cpsr
    mrs r0, spsr
    msr cpsr_c, r0
    msr cpsr_f, #0
    clz r0, r1
    rev r0, r1
    rev16 r0, r1
    revsh r0, r1
    uxtb r0, r1
    uxth r0, r1
    sxtb r0, r1
    sxth r0, r1
    uxtab r0, r1, r2
    uxtab16 r0, r1, r2
    uxtah r0, r1, r2
    sxtab16 r0, r1, r2
    smlabt r0, r1, r2, r3
    smlabb r0, r1, r2, r3
    smlalbb r0, r1, r2, r3
    smulbb r0, r1, r2
    smulwb r0, r1, r2
    smlawb r0, r1, r2, r3
    qadd r0, r1, r2
    qsub r0, r1, r2
    qdadd r0, r1, r2
    qdsub r0, r1, r2
    ssat r0, #8, r1
    ssat r0, #8, r1, lsl #2
    usat r0, #8, r1
    sel r0, r1, r2
    pkhbt r0, r1, r2
    pkhtb r0, r1, r2, asr #4
    sadd16 r0, r1, r2
    sasx r0, r1, r2
    ssub16 r0, r1, r2
    sadd8 r0, r1, r2
    shadd8 r0, r1, r2
    smlad r0, r1, r2, r3
    usad8 r0, r1, r2
    usada8 r0, r1, r2, r3
    mul r0, r1, r2
    mla r0, r1, r2, r3
    umull r0, r1, r2, r3
    smlal r0, r1, r2, r3
    smull r0, r1, r2, r3
    mlaeq r0, r1, r2, r3
    bx r0
    blx r0
    bxj r0
    mov r0, r1, lsl #2
    mov r0, r1, ror r2
    add r0, r1, r2, lsl #3
    adc r0, r1, #1
    rsb r0, r1, #0
    rsc r0, r1, r2
    and r0, r1, #0xff00
    tst r0, r1
    cmp r0, #0
    cmn r0, r1
    teq r0, r1
    mvn r0, r1, asr #31
    ldr r0, [r1, -r2, lsl #2]!
    ldr r0, [pc, #16]
    str r0, [r1], #4
    ldmia r0!, {r1-r4}
    stmdb sp!, {r4-r11, lr}
    ldmda r0, {r0-r3}
    stmib r0, {r1, r3}
    b .+8
    bl .+8
    blx .+8
    svc #0
    svc #0x123456
    bkpt #0
    pld [r0]
    pld [r0, #64]
    mcrr p15, 0, r0, r1, c0
    mrrc p15, 0, r0, r1, c0
    ldrex r0, [r1]
    strex r0, r2, [r1]
    mrc p15, 0, r0, c13, c0, 3
    mcr p15, 0, r0, c7, c10, 5
    mrc p10, 7, r0, c1, c0, 0
    cdp p10, 0, c0, c1, c2, 0
    ldc p10, cr0, [r0]
    stc p10, cr0, [r0, #4]

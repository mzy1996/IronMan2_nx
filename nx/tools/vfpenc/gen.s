    .syntax unified
    .arm
    .text
    vmul.f32 s0, s1, s2
    vmla.f32 s0, s1, s2
    vmls.f32 s0, s1, s2
    vnmla.f32 s0, s1, s2
    vnmls.f32 s0, s1, s2
    vnmul.f32 s0, s1, s2
    vadd.f32 s0, s1, s2
    vsub.f32 s0, s1, s2
    vdiv.f32 s0, s1, s2
    vabs.f32 s0, s1
    vneg.f32 s0, s1
    vsqrt.f32 s0, s1
    vcmp.f32 s0, s1
    vcmpe.f32 s0, s1
    vcmp.f32 s0, #0
    vmov.f32 s0, s1
    vmov.f32 s0, #1.0
    vmov.f64 d0, #1.0
    vcvt.f32.s32 s0, s1
    vcvt.f32.u32 s0, s1
    vcvt.s32.f32 s0, s1
    vcvt.u32.f32 s0, s1
    vcvt.f64.f32 d0, s1
    vcvt.f32.f64 s0, d1
    vmov r0, s0
    vmov s0, r0
    vmov r0, r1, d0
    vmov d0, r0, r1
    vmrs r0, fpscr
    vmrs r0, fpexc
    vmsr fpscr, r0
    vmsr fpexc, r0
    vldr s0, [r0]
    vstr s0, [r0]
    vldr d0, [r0]
    vstr d0, [r0]
    vldmia r0, {s0-s3}
    vstmia r0, {s0-s3}
    vldmia r0!, {d0-d1}
    vstmia r0!, {d0-d1}
    vpush {d8-d15}
    vpop {d8-d15}
    vmul.f32 s8, s16, s0
    vmla.f32 s8, s20, s1
    vadd.f32 s24, s24, s20
    vdiv.f64 d0, d1, d2
    vmla.f64 d0, d1, d2
    vcvtr.s32.f32 s0, s1
    vmov.f64 d0, d1

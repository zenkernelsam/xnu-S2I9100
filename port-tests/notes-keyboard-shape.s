.syntax unified
.thumb
.fpu neon
.text
.p2align 2
.global notes_keyboard_shape
notes_keyboard_shape:
    /* Original initWithCoder: has finished all fields; r4 is new UIKBShape.
       Modify its decoded coordinate space before it is returned to UIKit. */
    push.w {r0-r12,lr}
    mrs r12,APSR
    sub sp,#8
    str r12,[sp]
    vpush {d0-d15}
    vpush {d16-d31}
    sub sp,#8
    vmrs r12,fpscr
    str r12,[sp]
    /* Only fixed, unscaled 320x216 phone geometry with no percentage model.
       Both resolved and padded x/width must be finite and inside canvas.
       Validate every field before writing either rectangle. */
    cmp r4,#0
    beq restore
    ldr r0,[r4,#4]
    cmp r0,#0
    bne restore
    ldrb r0,[r4,#60]
    cmp r0,#0
    bne restore
    movw r0,#0
    movt r0,#0x43a0
    vmov s8,r0                  /*320*/
    movw r0,#0
    movt r0,#0x4358
    vmov s10,r0                 /*216*/
    add.w r5,r4,#24
    movs r6,#2
check_rect:
    vldr s0,[r5]
    vldr s2,[r5,#4]
    vldr s4,[r5,#8]
    vldr s6,[r5,#12]
    vcmp.f32 s0,#0
    vmrs APSR_nzcv,fpscr
    blt restore
    bvs restore
    vcmp.f32 s4,#0
    vmrs APSR_nzcv,fpscr
    blt restore
    bvs restore
    vadd.f32 s12,s0,s4
    vcmp.f32 s12,s8
    vmrs APSR_nzcv,fpscr
    bgt restore
    bvs restore
    vcmp.f32 s2,#0
    vmrs APSR_nzcv,fpscr
    blt restore
    bvs restore
    vcmp.f32 s6,#0
    vmrs APSR_nzcv,fpscr
    blt restore
    bvs restore
    vadd.f32 s12,s2,s6
    vcmp.f32 s12,s10
    vmrs APSR_nzcv,fpscr
    bgt restore
    bvs restore
    add r5,#16
    subs r6,#1
    bne check_rect
    movw r0,#0
    movt r0,#0x3f90
    vmov s8,r0                 /*1.125*/
    vldr s0,[r4,#24]
    vldr s2,[r4,#32]
    vldr s4,[r4,#40]
    vldr s6,[r4,#48]
    vmul.f32 s0,s0,s8
    vmul.f32 s2,s2,s8
    vmul.f32 s4,s4,s8
    vmul.f32 s6,s6,s8
    vstr s0,[r4,#24]
    vstr s2,[r4,#32]
    vstr s4,[r4,#40]
    vstr s6,[r4,#48]
restore:
    ldr r12,[sp]
    vmsr fpscr,r12
    add sp,#8
    vpop {d16-d31}
    vpop {d0-d15}
    ldr r12,[sp]
    add sp,#8
    msr APSR_nzcvqg,r12
    pop.w {r0-r12,lr}
    /* Exact last 8 bytes of the original method at 331ef448. */
    mov r0,r4
    pop.w {r8,sl,fp}
    pop {r4-r7,pc}

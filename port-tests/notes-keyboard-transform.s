.syntax unified
.thumb
.fpu neon
.text
.p2align 2
.global notes_keyboard_transform
notes_keyboard_transform:
    /* At original updateKeyboardForKeyplane's final setBounds setup.
       s0/s2 carry the union size. Keep all original state for continuation. */
    push.w {r0-r12,lr}
    mrs r12, APSR
    sub sp, #8
    str r12, [sp]
    vpush {d0-d15}
    vpush {d16-d31}
    sub sp, #8
    vmrs r12, fpscr
    str r12, [sp]
    vmov r0, s0
    movw r1, #0
    movt r1, #0x43a0
    cmp r0, r1
    bne restore
    vmov r0, s2
    movw r1, #0
    movt r1, #0x4358
    cmp r0, r1
    bne restore
    /* Original local [sp+0x1c] contains the receiving layout. r7 is the
       original frame anchor; original aligned SP = (r7-0x28)&~15 -0xc0. */
    sub.w r0, r7, #0x28
    bic r0, r0, #15
    sub.w r0, r0, #0xc0
    ldr r4, [r0, #0x1c]
    mov r0, r4
.global notes_keyboard_superview
notes_keyboard_superview:
    movw r12, #0
    movt r12, #0
    blx r12
    cmp r0, #0
    beq.w restore
    /* Original UIView bounds uses objc_msgSend_stret. */
    mov r1, r0
    sub sp, #16
    mov r0, sp
.global notes_keyboard_bounds_selector
notes_keyboard_bounds_selector:
    movw r2, #0
    movt r2, #0
.global notes_keyboard_stret
notes_keyboard_stret:
    movw r12, #0
    movt r12, #0
    blx r12
    ldr r0, [sp, #8]
    ldr r1, [sp, #12]
    add sp, #16
    movw r2, #0
    movt r2, #0x43b4
    cmp r0, r2
    bne restore
    movw r2, #0
    movt r2, #0x4358
    cmp r1, r2
    bne restore
    sub sp, #24
    mov r0, sp
    mov r1, r4
.global notes_keyboard_transform_getter
notes_keyboard_transform_getter:
    movw r2, #0
    movt r2, #0
.global notes_keyboard_stret_transform
notes_keyboard_stret_transform:
    movw r12, #0
    movt r12, #0
    blx r12
    ldr r0, [sp, #4]
    ldr r1, [sp, #8]
    ldr r2, [sp, #20]
    orrs r0, r1
    orrs r0, r2
    bne foreign_transform
    ldr r0, [sp, #12]
    movw r1, #0
    movt r1, #0x3f80
    cmp r0, r1
    bne foreign_transform
    ldr r0, [sp]
    ldr r2, [sp, #16]
    cmp r0, r1
    bne already_scaled
    cmp r2, #0
    bne foreign_transform
    b transform_ok
already_scaled:
    movw r1, #0
    movt r1, #0x3f90
    cmp r0, r1
    bne foreign_transform
    movw r1, #0
    movt r1, #0x41a0
    cmp r2, r1
    bne foreign_transform
transform_ok:
    add sp, #24
    /* Horizontal affine 1.125, translation20 maps center160, width320
       to center180, width360. UIKit applies its inverse for hit testing. */
    sub sp, #16
    movw r0, #0
    movt r0, #0x3f80
    str r0, [sp]          /* d = 1 */
    movw r0, #0
    movt r0, #0x41a0
    str r0, [sp, #4]      /* tx = 20 */
    movs r0, #0
    str r0, [sp, #8]      /* ty = 0 */
    mov r0, r4
.global notes_keyboard_transform_selector
notes_keyboard_transform_selector:
    movw r1, #0
    movt r1, #0
    movw r2, #0
    movt r2, #0x3f90      /* a = 1.125 */
    movs r3, #0           /* b = 0 */
    str r3, [sp, #12]     /* padding */
    /* c is at stack0 for six-float struct arguments: r2/a r3/b,
       c,d,tx,ty at sp0/4/8/12. */
    movw r12, #0
    movt r12, #0x3f80
    str r3, [sp]
    str r12, [sp, #4]
    movw r12, #0
    movt r12, #0x41a0
    str r12, [sp, #8]
    str r3, [sp, #12]
.global notes_keyboard_msgsend
notes_keyboard_msgsend:
    movw r12, #0
    movt r12, #0
    blx r12
    add sp, #16
    b restore
foreign_transform:
    add sp, #24
restore:
    ldr r12, [sp]
    vmsr fpscr, r12
    add sp, #8
    vpop {d16-d31}
    vpop {d0-d15}
    ldr r12, [sp]
    add sp, #8
    msr APSR_nzcvqg, r12
    pop.w {r0-r12,lr}
    /* Exact displaced 12B at330333c8, then original continuation. */
    movw r0, #0x5204
    movs r2, #0
    movt r0, #0x67a
    movs r3, #0
    .p2align 2
.global notes_keyboard_continue
notes_keyboard_continue:
    ldr.w pc, [pc]
    .word 0

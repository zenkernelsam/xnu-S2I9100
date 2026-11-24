.syntax unified
.thumb
.text
.p2align 2
.global notes_navbar_template
notes_navbar_template:
    /* Original Notes prologue keeps incoming CGRect width/height at
       r7+8/+12. Image is retained in r4; caller's stack is 8-byte aligned. */
    sub sp, #16
    ldr.w r12, [r7, #8]
    str.w r12, [sp]
    ldr.w r12, [r7, #12]
    str.w r12, [sp, #4]
    movs r0, #17
    str r0, [sp, #8]
    mov.w r0, #0x3f800000
    str r0, [sp, #12]
    mov r0, r4
.global notes_navbar_selector
notes_navbar_selector:
    movw r1, #0
    movt r1, #0
    movs r2, #0
    movs r3, #0
.global notes_navbar_msgsend
notes_navbar_msgsend:
    movw r12, #0
    movt r12, #0
    blx r12
    add sp, #16
.global notes_navbar_return
notes_navbar_return:
    movw r12, #0
    movt r12, #0
    bx r12

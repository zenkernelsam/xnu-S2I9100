.syntax unified
.thumb
.fpu neon
.text
.p2align 2
.global notes_artwork_template
notes_artwork_template:
    push.w {r0-r12, lr}
    mrs r12, apsr
    sub sp, #8
    str r12, [sp]
    vpush {d0-d7}
    vpush {d16-d31}
    sub sp, #8
    vmrs r12, fpscr
    str r12, [sp]
.global notes_artwork_class
notes_artwork_class:
    movw r0, #0
    movt r0, #0
.global notes_artwork_selector
notes_artwork_selector:
    movw r1, #0
    movt r1, #0
    mov.w r2, #0x40000000
.global notes_artwork_setter
notes_artwork_setter:
    movw r12, #0
    movt r12, #0
    blx r12
    ldr r12, [sp]
    vmsr fpscr, r12
    add sp, #8
    vpop {d16-d31}
    vpop {d0-d7}
    ldr r12, [sp]
    add sp, #8
    msr apsr_nzcvqg, r12
    pop.w {r0-r12, lr}
    mov r0, r2
    .p2align 2
    .word 0xf000f8df
.global notes_artwork_return
notes_artwork_return:
    .word 0

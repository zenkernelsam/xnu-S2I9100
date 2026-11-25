.syntax unified
.thumb
.fpu neon
.text
.p2align 2
.global va_lock_event
va_lock_event:
    /* Exact caller registers, flags, FP state remain original. r0 is an
       explicit event number for the real getpid syscall observer only. */
    push.w {r0-r12,lr}
    mrs r12, APSR
    sub sp, #8
    str r12, [sp]
    vpush {d0-d15}
    vpush {d16-d31}
    sub sp, #8
    vmrs r12, fpscr
    str r12, [sp]
    movs r0, #1
    mov.w r12, #20
    svc #0x80
    ldr r12, [sp]
    vmsr fpscr, r12
    add sp, #8
    vpop {d16-d31}
    vpop {d0-d15}
    ldr r12, [sp]
    add sp, #8
    msr APSR_nzcvqg, r12
    pop.w {r0-r12,lr}
    /* phase1 at1354 succeeds: execute owner publish and normal return.
       phase2 at1432 releases: replace tail with original bytes + branch. */
    movs r0, #1
    str r5, [r4, #8]
    pop {r4-r7,pc}
    nop

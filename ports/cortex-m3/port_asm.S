/*
 * Kestrel RTOS - ARM Cortex-M3 port, exception handlers.
 *
 * Offset 0 of k_task_t is the saved stack pointer (see kestrel.h).
 */
    .syntax unified
    .cpu cortex-m3
    .thumb

#ifndef K_PORT_BASEPRI
#define K_PORT_BASEPRI 0x40
#endif

    .text

/*
 * PendSV: the context switch.
 * Entered with r0-r3, r12, lr, pc, xPSR of the outgoing task already
 * stacked on its PSP by the hardware.
 */
    .global PendSV_Handler
    .type PendSV_Handler, %function
    .thumb_func
PendSV_Handler:
    mrs     r0, psp
    isb
    ldr     r3, =k_current
    ldr     r2, [r3]                /* r2 = outgoing task             */
    stmdb   r0!, {r4-r11}           /* save callee-saved registers    */
    str     r0, [r2]                /* outgoing->sp = r0              */

    stmdb   sp!, {r3, lr}           /* keep EXC_RETURN, 8-byte align  */
    mov     r0, #K_PORT_BASEPRI
    msr     basepri, r0             /* lock the kernel while we pick  */
    dsb
    isb
    bl      k_sched_switch          /* k_current = next task          */
    mov     r0, #0
    msr     basepri, r0
    ldmia   sp!, {r3, lr}

    ldr     r1, [r3]                /* r1 = incoming task             */
    ldr     r0, [r1]                /* r0 = incoming->sp              */
    ldmia   r0!, {r4-r11}
    msr     psp, r0
    isb
    bx      lr                      /* hardware pops the rest         */
    .size PendSV_Handler, .-PendSV_Handler

/*
 * SVC 0: start the first task. Its stack was prepared by port_task_init
 * to look as if it had been switched out by PendSV.
 */
    .global SVC_Handler
    .type SVC_Handler, %function
    .thumb_func
SVC_Handler:
    ldr     r3, =k_current
    ldr     r1, [r3]
    ldr     r0, [r1]
    ldmia   r0!, {r4-r11}
    msr     psp, r0
    isb
    mov     r0, #0
    msr     basepri, r0             /* kernel interrupts now allowed   */
    ldr     lr, =0xFFFFFFFD         /* return to Thread mode, use PSP  */
    bx      lr
    .size SVC_Handler, .-SVC_Handler

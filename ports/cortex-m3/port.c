/*
 * Kestrel RTOS - ARM Cortex-M3 port, C part.
 *
 * Context-switch model
 *   - Tasks run in Thread mode on the process stack (PSP); handlers and
 *     the kernel's boot code use the main stack (MSP). Each task's stack
 *     therefore only needs room for the task itself plus one exception
 *     frame, never for nested interrupts.
 *   - On exception entry the hardware pushes r0-r3, r12, lr, pc, xPSR onto
 *     the PSP. PendSV (port_asm.S) pushes the remaining r4-r11 and stores
 *     the resulting stack pointer in k_current->sp. Restoring a task is
 *     the mirror image.
 *   - The first task is started with an SVC, so that it is entered
 *     through a genuine exception return exactly like every later switch.
 */
#include "../../kernel/internal.h"

#define SCB_VTOR (*(volatile uint32_t *)0xE000ED08u)
#define SCB_SHPR3 (*(volatile uint32_t *)0xE000ED20u)
#define SYST_CSR (*(volatile uint32_t *)0xE000E010u)
#define SYST_RVR (*(volatile uint32_t *)0xE000E014u)
#define SYST_CVR (*(volatile uint32_t *)0xE000E018u)

#define XPSR_THUMB 0x01000000u

static void task_return(void)
{
    /* A task function returned: retire the task cleanly. */
    k_task_exit();
}

void port_task_init(k_task_t *t, void (*entry)(void *), void *arg)
{
    uint32_t *sp = (uint32_t *)((uint8_t *)t->stack_base + t->stack_bytes);

    /* Frame popped by the hardware on exception return. */
    *--sp = XPSR_THUMB;                       /* xPSR: Thumb state     */
    *--sp = (uint32_t)(uintptr_t)entry & ~1u; /* PC: where to start    */
    *--sp = (uint32_t)(uintptr_t)task_return; /* LR: if entry returns  */
    *--sp = 0x12121212u;                      /* r12                   */
    *--sp = 0x03030303u;                      /* r3                    */
    *--sp = 0x02020202u;                      /* r2                    */
    *--sp = 0x01010101u;                      /* r1                    */
    *--sp = (uint32_t)(uintptr_t)arg;         /* r0: the task argument */

    /* Frame popped by PendSV / SVC: r11 down to r4 (recognisable junk
     * makes a corrupted context easy to spot in a debugger). */
    for (uint32_t r = 11; r >= 4; r--) {
        *--sp = r * 0x01010101u;
    }
    t->sp = sp;
}

void SysTick_Handler(void)
{
    if (k_tick()) {
        port_yield();
    }
}

void port_start(void)
{
    /* Mask kernel interrupts until the first task is running: a SysTick
     * that pended PendSV now would save a context that does not exist. */
    (void)port_irq_save();

    SCB_SHPR3 |= (K_PORT_KERNEL_IRQ_PRIO << 16) | (K_PORT_KERNEL_IRQ_PRIO << 24);

    SYST_RVR = k_port_cpu_hz / K_CFG_TICK_HZ - 1u;
    SYST_CVR = 0;
    SYST_CSR = 0x7u; /* core clock, interrupt enabled, counter enabled */

    __asm volatile(
        /* Reclaim the whole main stack: nothing below us returns. */
        "ldr r0, =0xE000ED08 \n"
        "ldr r0, [r0]        \n"
        "ldr r0, [r0]        \n"
        "msr msp, r0         \n"
        "cpsie i             \n"
        "cpsie f             \n"
        "dsb                 \n"
        "isb                 \n"
        "svc 0               \n"
        "nop                 \n" ::: "r0", "memory");
    for (;;) {
    }
}

void port_idle(void)
{
    __asm volatile("wfi");
}

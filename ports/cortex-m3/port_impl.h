/*
 * Kestrel RTOS - ARM Cortex-M3 port, inline part.
 *
 * Critical sections use BASEPRI rather than PRIMASK (cpsid i). Raising
 * BASEPRI to K_PORT_BASEPRI masks only interrupts whose priority value is
 * >= K_PORT_BASEPRI, i.e. the kernel-aware ones. Interrupts that are more
 * urgent (numerically smaller) keep running even inside the kernel, so
 * time-critical handlers see no added latency from the RTOS. The price:
 * those handlers must never call a Kestrel function.
 *
 *   priority value   0x00  0x20 | 0x40 ... 0xC0     0xE0
 *                    zero-latency| kernel-aware ISRs PendSV, SysTick
 *                    (no kernel) | (may call k_*_give/send with K_NO_WAIT)
 */
#ifndef KESTREL_PORT_IMPL_H
#define KESTREL_PORT_IMPL_H

#include <stdbool.h>
#include <stdint.h>

#ifndef K_PORT_BASEPRI
#define K_PORT_BASEPRI 0x40u /* see table above */
#endif

#define K_PORT_KERNEL_IRQ_PRIO 0xE0u /* PendSV and SysTick: least urgent */

#define K_SCB_ICSR (*(volatile uint32_t *)0xE000ED04u)
#define K_SCB_ICSR_PENDSVSET (1u << 28)

typedef struct {
    uint32_t unused;
} port_tcb_t;

static inline uint32_t port_irq_save(void)
{
    uint32_t old;
    uint32_t mask = K_PORT_BASEPRI;
    __asm volatile("mrs %0, basepri" : "=r"(old));
    /* BASEPRI_MAX only ever raises the mask, so nesting from an ISR that
     * already runs at a higher mask is harmless. */
    __asm volatile("msr basepri_max, %0\n\tisb\n\tdsb" ::"r"(mask) : "memory");
    return old;
}

static inline void port_irq_restore(uint32_t key)
{
    __asm volatile("msr basepri, %0\n\tisb" ::"r"(key) : "memory");
}

static inline void port_yield(void)
{
    /* Pend PendSV. It has the lowest priority, so it runs only once no
     * other handler is active and BASEPRI has dropped to zero: every
     * context switch is automatically deferred to a safe point. */
    K_SCB_ICSR = K_SCB_ICSR_PENDSVSET;
    __asm volatile("dsb\n\tisb" ::: "memory");
}

static inline bool port_in_isr(void)
{
    uint32_t ipsr;
    __asm volatile("mrs %0, ipsr" : "=r"(ipsr));
    return ipsr != 0;
}

/* CPU clock used to program SysTick; set by the board support package. */
extern uint32_t k_port_cpu_hz;

#endif /* KESTREL_PORT_IMPL_H */

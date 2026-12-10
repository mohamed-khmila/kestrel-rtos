/*
 * Kestrel RTOS - the contract between the portable kernel and a port.
 *
 * The kernel is written as a pure state machine: it decides *which* task
 * should run, and the port is the only code that knows *how* to stop one
 * task and resume another. Two ports ship with Kestrel:
 *
 *   ports/cortex-m3  real preemptive port (PendSV/SysTick/BASEPRI)
 *   ports/posix      deterministic simulator on ucontext, used by the
 *                    host unit tests
 *
 * A port provides "port_impl.h" (on the include path) which must define:
 *
 *   typedef ... port_tcb_t;                 per-task port data
 *   uint32_t port_irq_save(void);           mask kernel-aware interrupts,
 *                                           return previous mask (nests)
 *   void     port_irq_restore(uint32_t);    restore a saved mask
 *   void     port_yield(void);              request a context switch; it
 *                                           MUST be deferred until the
 *                                           mask is fully restored
 *   bool     port_in_isr(void);             true in interrupt context
 *
 * and implements the functions declared below.
 */
#ifndef KESTREL_PORT_H
#define KESTREL_PORT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "port_impl.h"

struct k_task;

/*
 * Build the initial context of a task so that the first switch to it
 * "returns" into entry(arg). When entry returns, the task must end up in
 * k_task_exit(). Sets t->sp (or the port's equivalent).
 */
void port_task_init(struct k_task *t, void (*entry)(void *), void *arg);

/* Start the first task (k_current). Does not return on real hardware. */
void port_start(void);

/* Called repeatedly by the idle task. Typically executes WFI. */
void port_idle(void);

#endif /* KESTREL_PORT_H */

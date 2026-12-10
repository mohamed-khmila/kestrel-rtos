/*
 * Kestrel RTOS - kernel-private declarations shared by the kernel files
 * and the ports. Applications must not include this header.
 */
#ifndef KESTREL_INTERNAL_H
#define KESTREL_INTERNAL_H

#include "kestrel/kestrel.h"

#define K_STACK_PAINT 0xA5A5A5A5u /* fill pattern for high-water marking */
#define K_STACK_CANARY 0xDEADC0DEu /* sentinel word at the bottom of a stack */

#define K_ASSERT(cond)                       \
    do {                                     \
        if (!(cond)) {                       \
            k_panic("assert: " #cond);       \
        }                                    \
    } while (0)

/* Task currently owning the CPU. Read by the port's context-switch code. */
extern k_task_t *volatile k_current;

/* Choose the next task to run and make it k_current. Called by the port
 * from its context-switch handler with kernel interrupts masked. */
void k_sched_switch(void);

/* Entry trampoline target when a task function returns. */
void k_task_exit(void);

/* Scheduler primitives, all called with kernel interrupts masked. */
void k_ready_insert(k_task_t *t);
void k_ready_remove(k_task_t *t);

/* Request a switch if a task more urgent than the current one is ready,
 * or the current task is no longer runnable. */
void k_resched(void);

/* Put the current task to sleep on `wait_list` (may be NULL for a plain
 * delay) for at most `timeout` ticks. The switch itself happens when the
 * caller restores the interrupt mask. */
void k_block_current(k_list_t *wait_list, k_tick_t timeout);

/* Make a blocked task ready again with the given wait result. */
void k_wake(k_task_t *t, int result);

/* First (most urgent) task in a wait queue, or NULL. */
k_task_t *k_waitq_first(const k_list_t *wq);

/* Change the effective priority of a task, keeping every queue it is in
 * correctly ordered and propagating priority inheritance down the chain
 * of mutex owners. */
void k_task_apply_prio(k_task_t *t, uint8_t prio);

/* The priority a task deserves: its base priority, raised to the most
 * urgent waiter of every mutex it holds. */
uint8_t k_task_deserved_prio(const k_task_t *t);

/* Called from k_tick when a task blocked on a mutex times out. */
void k_mutex_waiter_gone(k_mutex_t *m);

/* Minimal freestanding helpers (the kernel does not depend on libc). */
void k_memcpy(void *dst, const void *src, size_t n);

#endif /* KESTREL_INTERNAL_H */

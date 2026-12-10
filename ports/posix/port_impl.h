/*
 * Kestrel RTOS - POSIX simulator port, inline part.
 *
 * Every task gets its own ucontext and stack; a "context switch" is a
 * swapcontext() call. The simulator is single-threaded and fully
 * deterministic: time advances only when the idle task runs (nothing
 * else is ready) or when a test calls k_sim_tick(). This makes it
 * possible to assert exact scheduling traces in unit tests, which would
 * be flaky on real hardware.
 *
 * Critical sections are a nesting counter, and port_yield() inside a
 * critical section is deferred exactly like PendSV on Cortex-M. The host
 * port therefore exercises the same "wake now, switch on unlock" logic as
 * the real port.
 */
#ifndef KESTREL_PORT_IMPL_H
#define KESTREL_PORT_IMPL_H

#define _XOPEN_SOURCE 700
#include <stdbool.h>
#include <stdint.h>
#include <ucontext.h>

typedef struct {
    ucontext_t ctx;
    void *stack;
} port_tcb_t;

uint32_t port_irq_save(void);
void port_irq_restore(uint32_t key);
void port_yield(void);
bool port_in_isr(void);

/* ---- simulator controls, used by tests ------------------------------- */

typedef enum {
    K_SIM_RUNNING = 0,
    K_SIM_STOPPED,  /* a task called k_sim_stop() */
    K_SIM_IDLE,     /* nothing left to do: every task finished or sleeps forever */
    K_SIM_TIMEOUT,  /* the tick budget given to k_sim_set_tick_limit ran out */
} k_sim_result_t;

/* Return from k_start() to the test. */
void k_sim_stop(void);
/* Why k_start() returned. */
k_sim_result_t k_sim_result(void);
/* Stop the simulation after this many ticks (0 = no limit). */
void k_sim_set_tick_limit(uint32_t ticks);
/* Deliver one timer tick, as the SysTick interrupt would. */
void k_sim_tick(void);
/* Run fn(arg) in simulated interrupt context. */
void k_sim_isr(void (*fn)(void *), void *arg);

#endif

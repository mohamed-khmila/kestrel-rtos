/*
 * Kestrel RTOS - POSIX simulator port.
 */
#include <stdio.h>
#include <stdlib.h>

#include "../../kernel/internal.h"

#define SIM_STACK_BYTES (64u * 1024u)

static ucontext_t main_ctx;
static uint32_t irq_nesting;
static bool switch_pending;
static bool in_isr;
static k_sim_result_t sim_result;
static uint32_t tick_limit;

static void do_switch(void)
{
    switch_pending = false;
    k_task_t *prev = k_current;
    k_sched_switch();
    if (k_current != prev) {
        swapcontext(&prev->port.ctx, &k_current->port.ctx);
    }
}

uint32_t port_irq_save(void)
{
    return irq_nesting++;
}

void port_irq_restore(uint32_t key)
{
    irq_nesting = key;
    if (irq_nesting == 0 && switch_pending && !in_isr) {
        do_switch();
    }
}

void port_yield(void)
{
    if (irq_nesting > 0 || in_isr) {
        switch_pending = true; /* like pending PendSV */
        return;
    }
    do_switch();
}

bool port_in_isr(void)
{
    return in_isr;
}

/* The task argument is kept here until the task first runs. */
typedef struct {
    void (*entry)(void *);
    void *arg;
} boot_t;

static void boot(unsigned hi, unsigned lo)
{
    boot_t *b = (boot_t *)(((uintptr_t)hi << 32) | (uintptr_t)lo);
    void (*entry)(void *) = b->entry;
    void *arg = b->arg;
    free(b);
    entry(arg);
    k_task_exit();
}

void port_task_init(k_task_t *t, void (*entry)(void *), void *arg)
{
    boot_t *b = malloc(sizeof *b);
    if (b == NULL) {
        abort();
    }
    b->entry = entry;
    b->arg = arg;
    t->port.stack = malloc(SIM_STACK_BYTES);
    if (t->port.stack == NULL) {
        abort();
    }
    getcontext(&t->port.ctx);
    t->port.ctx.uc_stack.ss_sp = t->port.stack;
    t->port.ctx.uc_stack.ss_size = SIM_STACK_BYTES;
    t->port.ctx.uc_link = NULL;
    uintptr_t p = (uintptr_t)b;
    makecontext(&t->port.ctx, (void (*)(void))boot, 2, (unsigned)(p >> 32),
                (unsigned)(p & 0xFFFFFFFFu));
    t->sp = t->port.stack; /* unused by this port, but keeps sp meaningful */
}

void port_start(void)
{
    sim_result = K_SIM_RUNNING;
    irq_nesting = 0;
    switch_pending = false;
    in_isr = false;
    swapcontext(&main_ctx, &k_current->port.ctx);
    /* back here when the simulation ends */
}

static void sim_end(k_sim_result_t why)
{
    sim_result = why;
    swapcontext(&k_current->port.ctx, &main_ctx);
}

void k_sim_stop(void)
{
    sim_end(K_SIM_STOPPED);
}

k_sim_result_t k_sim_result(void)
{
    return sim_result;
}

void k_sim_set_tick_limit(uint32_t ticks)
{
    tick_limit = ticks;
}

static void tick_isr(void *arg)
{
    (void)arg;
    if (k_tick()) {
        port_yield();
    }
}

void k_sim_isr(void (*fn)(void *), void *arg)
{
    bool was = in_isr;
    in_isr = true;
    fn(arg);
    in_isr = was;
    if (!in_isr && irq_nesting == 0 && switch_pending) {
        do_switch(); /* interrupt exit: the pended switch happens now */
    }
}

void k_sim_tick(void)
{
    if (tick_limit != 0 && k_ticks() >= tick_limit) {
        sim_end(K_SIM_TIMEOUT);
        return;
    }
    k_sim_isr(tick_isr, NULL);
}

/* Is any task other than idle still able to run in the future? */
static bool anyone_waiting_on_time(void)
{
    for (k_task_t *t = k_task_next(NULL); t != NULL; t = k_task_next(t)) {
        if (t->state == K_TASK_BLOCKED && k_node_linked(&t->sched_node)) {
            return true;
        }
    }
    return false;
}

void port_idle(void)
{
    /* Idle runs only when nothing else is ready. If nobody waits for a
     * timeout, nothing can ever happen again: end the simulation. */
    if (!anyone_waiting_on_time()) {
        sim_end(K_SIM_IDLE);
        return;
    }
    k_sim_tick();
}

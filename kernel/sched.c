/*
 * Kestrel RTOS - scheduler, tasks and time.
 *
 * Data structures
 *
 *   ready[p]      one FIFO per priority level holding every runnable task
 *                 of priority p (the running task stays at the head of its
 *                 own queue while it runs)
 *   ready_bitmap  bit p is set when ready[p] is non-empty, so the most
 *                 urgent runnable task is found with a single CLZ
 *                 instruction: O(1) regardless of the number of tasks
 *   delay_list    tasks with a timeout, sorted by wake-up tick, so a tick
 *                 only ever inspects the head of the list
 *
 * Every function that touches these structures runs with kernel
 * interrupts masked (port_irq_save/restore). Context switches requested
 * inside such a region are deferred by the port until the mask is lifted,
 * which is what makes "wake a task, then switch" race-free.
 */
#include "internal.h"

#define K_NUM_PRIOS (K_PRIO_MAX + 1u)

k_task_t *volatile k_current;

static k_list_t ready[K_NUM_PRIOS];
static uint32_t ready_bitmap;
static k_list_t delay_list;
static volatile k_tick_t tick_count;
static uint32_t switch_count;
static bool started;
static k_task_t *all_tasks;

static k_task_t idle_task;
static uint32_t idle_stack[K_CFG_IDLE_STACK_BYTES / sizeof(uint32_t)];

/* Wrap-safe "a is later than b" for 32-bit tick counters. */
static inline bool tick_after(k_tick_t a, k_tick_t b)
{
    return (int32_t)(a - b) > 0;
}

static inline uint8_t highest_ready_prio(void)
{
    /* The idle task is always ready, so the bitmap is never zero. */
    return (uint8_t)(31u - (uint32_t)__builtin_clz(ready_bitmap));
}

/* ---- weak hooks ------------------------------------------------------ */

__attribute__((weak)) void k_idle_hook(void) {}
__attribute__((weak)) void k_tick_hook(void) {}

__attribute__((weak)) void k_panic(const char *why)
{
    (void)why;
    (void)port_irq_save();
    for (;;) {
    }
}

__attribute__((weak)) void k_stack_overflow_hook(k_task_t *t)
{
    (void)t;
    k_panic("stack overflow");
}

void k_memcpy(void *dst, const void *src, size_t n)
{
    uint8_t *d = dst;
    const uint8_t *s = src;
    while (n--) {
        *d++ = *s++;
    }
}

/* ---- queue primitives ------------------------------------------------ */

void k_ready_insert(k_task_t *t)
{
    k_list_push_back(&ready[t->prio], &t->sched_node);
    ready_bitmap |= 1u << t->prio;
}

void k_ready_remove(k_task_t *t)
{
    k_list_remove(&t->sched_node);
    if (k_list_empty(&ready[t->prio])) {
        ready_bitmap &= ~(1u << t->prio);
    }
}

/* Delay list: ascending wake tick, FIFO among equal ticks. */
static void delay_insert(k_task_t *t)
{
    k_node_t *pos = delay_list.head.next;
    while (pos != &delay_list.head) {
        const k_task_t *o = pos->owner;
        if (tick_after(o->wake_tick, t->wake_tick)) {
            break;
        }
        pos = pos->next;
    }
    k_list_insert_before(pos, &t->sched_node);
}

/* Wait queues: descending priority, FIFO among equal priorities. Waking
 * the head therefore always wakes the most urgent waiter, and two waiters
 * of the same priority are served in arrival order (no starvation). */
static void waitq_insert(k_list_t *wq, k_task_t *t)
{
    k_node_t *pos = wq->head.next;
    while (pos != &wq->head) {
        const k_task_t *o = pos->owner;
        if (o->prio < t->prio) {
            break;
        }
        pos = pos->next;
    }
    k_list_insert_before(pos, &t->event_node);
    t->wait_list = wq;
}

k_task_t *k_waitq_first(const k_list_t *wq)
{
    k_node_t *n = k_list_first(wq);
    return n ? (k_task_t *)n->owner : NULL;
}

/* ---- scheduling decisions -------------------------------------------- */

void k_resched(void)
{
    if (!started) {
        return;
    }
    if (k_current->state != K_TASK_READY || highest_ready_prio() > k_current->prio) {
        port_yield();
    }
}

void k_sched_switch(void)
{
    k_task_t *cur = k_current;

#if K_CFG_STACK_CHECK
    if (cur != NULL && cur->stack_base != NULL && cur->stack_base[0] != K_STACK_CANARY) {
        k_stack_overflow_hook(cur);
    }
#endif

    k_task_t *next = ready[highest_ready_prio()].head.next->owner;
    if (next != cur) {
        next->switches_in++;
        switch_count++;
    }
    k_current = next;
}

void k_block_current(k_list_t *wait_list, k_tick_t timeout)
{
    k_task_t *t = k_current;

    k_ready_remove(t);
    t->state = K_TASK_BLOCKED;
    t->wait_result = K_ETIMEOUT;
    if (wait_list != NULL) {
        waitq_insert(wait_list, t);
    }
    if (timeout != K_FOREVER) {
        if (timeout > 0x7FFFFFFFu) {
            timeout = 0x7FFFFFFFu; /* keep tick_after() unambiguous */
        }
        t->wake_tick = tick_count + timeout;
        delay_insert(t);
    }
    port_yield();
}

void k_wake(k_task_t *t, int result)
{
    if (k_node_linked(&t->event_node)) {
        k_list_remove(&t->event_node);
    }
    t->wait_list = NULL;
    if (k_node_linked(&t->sched_node)) {
        k_list_remove(&t->sched_node); /* pending timeout */
    }
    t->wait_result = result;
    t->state = K_TASK_READY;
    k_ready_insert(t);
}

/* ---- priorities and inheritance -------------------------------------- */

uint8_t k_task_deserved_prio(const k_task_t *t)
{
    uint8_t p = t->base_prio;
    K_LIST_FOREACH (&t->held_mutexes, it) {
        const k_mutex_t *m = it->owner;
        const k_task_t *w = k_waitq_first(&m->waiters);
        if (w != NULL && w->prio > p) {
            p = w->prio;
        }
    }
    return p;
}

void k_task_apply_prio(k_task_t *t, uint8_t prio)
{
    /*
     * Walk the chain   t --waits on--> mutex --owned by--> owner --> ...
     * Raising a waiter can raise the owner of the mutex it waits for, which
     * may itself be waiting on another mutex, and so on. The walk stops as
     * soon as a priority does not change, or after K_CFG_PI_MAX_DEPTH hops.
     */
    for (unsigned depth = 0; depth < K_CFG_PI_MAX_DEPTH; depth++) {
        if (t->prio == prio) {
            break;
        }
        if (t->state == K_TASK_READY) {
            k_ready_remove(t);
            t->prio = prio;
            if (t == k_current) {
                /* keep the running task at the head of its new level */
                k_list_push_front(&ready[prio], &t->sched_node);
                ready_bitmap |= 1u << prio;
            } else {
                k_ready_insert(t);
            }
            break;
        }
        t->prio = prio;
        if (t->state != K_TASK_BLOCKED) {
            break;
        }
        if (t->wait_list != NULL) {
            /* re-sort ourselves inside the wait queue we sleep in */
            k_list_t *wq = t->wait_list;
            k_list_remove(&t->event_node);
            waitq_insert(wq, t);
        }
        if (t->blocked_on == NULL || t->blocked_on->owner == NULL) {
            break;
        }
        t = t->blocked_on->owner;
        prio = k_task_deserved_prio(t);
    }
    k_resched();
}

/* ---- kernel lifecycle ------------------------------------------------ */

static void idle_entry(void *arg)
{
    (void)arg;
    for (;;) {
        k_idle_hook();
        port_idle();
    }
}

static int task_setup(k_task_t *t, const char *name, void (*entry)(void *),
                      void *arg, uint8_t prio, void *stack, size_t stack_bytes)
{
    /* Align the stack to 8 bytes, as required by the ARM AAPCS. */
    /* A TCB may be reused once its task has exited, never while alive. */
    bool registered = false;
    for (k_task_t *o = all_tasks; o != NULL; o = o->next_all) {
        if (o == t) {
            if (t->state != K_TASK_DEAD) {
                return K_EINVAL;
            }
            registered = true;
            break;
        }
    }

    uintptr_t lo = ((uintptr_t)stack + 7u) & ~(uintptr_t)7u;
    uintptr_t hi = ((uintptr_t)stack + stack_bytes) & ~(uintptr_t)7u;
    if (hi <= lo || hi - lo < 128u) {
        return K_EINVAL;
    }

    t->stack_base = (uint32_t *)lo;
    t->stack_bytes = hi - lo;
    for (size_t i = 0; i < t->stack_bytes / sizeof(uint32_t); i++) {
        t->stack_base[i] = K_STACK_PAINT;
    }
    t->stack_base[0] = K_STACK_CANARY;

    k_node_init(&t->sched_node, t);
    k_node_init(&t->event_node, t);
    k_list_init(&t->held_mutexes);
    t->wait_list = NULL;
    t->blocked_on = NULL;
    t->wait_data = NULL;
    t->wake_tick = 0;
    t->wait_result = K_OK;
    t->prio = prio;
    t->base_prio = prio;
    t->state = K_TASK_READY;
    t->name = name;
    t->run_ticks = 0;
    t->switches_in = 0;

    port_task_init(t, entry, arg);

    if (!registered) {
        t->next_all = all_tasks;
        all_tasks = t;
    }
    k_ready_insert(t);
    return K_OK;
}

void k_init(void)
{
    for (unsigned p = 0; p < K_NUM_PRIOS; p++) {
        k_list_init(&ready[p]);
    }
    k_list_init(&delay_list);
    ready_bitmap = 0;
    tick_count = 0;
    switch_count = 0;
    started = false;
    all_tasks = NULL;
    k_current = NULL;
    (void)task_setup(&idle_task, "idle", idle_entry, NULL, K_PRIO_IDLE,
                     idle_stack, sizeof idle_stack);
}

void k_start(void)
{
    uint32_t key = port_irq_save();
    started = true;
    k_current = NULL;
    k_sched_switch();
    port_irq_restore(key);
    port_start();
}

k_tick_t k_ticks(void)
{
    return tick_count;
}

uint32_t k_context_switches(void)
{
    return switch_count;
}

bool k_tick(void)
{
    uint32_t key = port_irq_save();
    bool need_switch = false;

    tick_count++;
    if (!started) {
        port_irq_restore(key);
        return false;
    }
    k_current->run_ticks++;
    k_tick_hook();

    /* Expire timeouts. The list is sorted, so we stop at the first task
     * whose deadline lies in the future. */
    for (;;) {
        k_node_t *n = k_list_first(&delay_list);
        if (n == NULL) {
            break;
        }
        k_task_t *t = n->owner;
        if (tick_after(t->wake_tick, tick_count)) {
            break;
        }
        k_mutex_t *m = t->blocked_on;
        t->blocked_on = NULL;
        k_wake(t, K_ETIMEOUT);
        if (m != NULL) {
            /* a mutex waiter gave up: its owner may lose a boost */
            k_mutex_waiter_gone(m);
        }
    }

#if K_CFG_TIMESLICE
    /* Round robin: the running task moves behind its equal-priority peers. */
    k_task_t *cur = k_current;
    if (cur->state == K_TASK_READY && k_list_has_many(&ready[cur->prio]) &&
        ready[cur->prio].head.next == &cur->sched_node) {
        k_list_remove(&cur->sched_node);
        k_list_push_back(&ready[cur->prio], &cur->sched_node);
        need_switch = true;
    }
#endif

    if (k_current->state != K_TASK_READY || highest_ready_prio() > k_current->prio) {
        need_switch = true;
    }
    port_irq_restore(key);
    return need_switch;
}

/* ---- task API -------------------------------------------------------- */

int k_task_create(k_task_t *t, const char *name, void (*entry)(void *),
                  void *arg, uint8_t prio, void *stack, size_t stack_bytes)
{
    if (t == NULL || entry == NULL || stack == NULL || prio == K_PRIO_IDLE ||
        prio > K_PRIO_MAX) {
        return K_EINVAL;
    }
    uint32_t key = port_irq_save();
    int rc = task_setup(t, name, entry, arg, prio, stack, stack_bytes);
    if (rc == K_OK) {
        k_resched();
    }
    port_irq_restore(key);
    return rc;
}

k_task_t *k_task_self(void)
{
    return k_current;
}

void k_yield(void)
{
    uint32_t key = port_irq_save();
    k_task_t *cur = k_current;
    if (k_list_has_many(&ready[cur->prio])) {
        k_list_remove(&cur->sched_node);
        k_list_push_back(&ready[cur->prio], &cur->sched_node);
        port_yield();
    }
    port_irq_restore(key);
}

void k_sleep(k_tick_t ticks)
{
    if (port_in_isr()) {
        return;
    }
    if (ticks == 0) {
        k_yield();
        return;
    }
    uint32_t key = port_irq_save();
    k_block_current(NULL, ticks);
    port_irq_restore(key);
}

int k_sleep_until(k_tick_t *last, k_tick_t period)
{
    if (port_in_isr() || last == NULL) {
        return K_EINVAL;
    }
    uint32_t key = port_irq_save();
    k_tick_t wake = *last + period;
    *last = wake;
    if (!tick_after(wake, tick_count)) {
        port_irq_restore(key);
        return K_ELATE;
    }
    k_block_current(NULL, wake - tick_count);
    port_irq_restore(key);
    return K_OK;
}

void k_task_exit(void)
{
    (void)port_irq_save();
    k_task_t *t = k_current;
    if (!k_list_empty(&t->held_mutexes)) {
        k_panic("task exited while holding a mutex");
    }
    k_ready_remove(t);
    t->state = K_TASK_DEAD;
    port_yield();
    port_irq_restore(0);
    /* not reached on a real port */
    for (;;) {
    }
}

void k_task_set_priority(k_task_t *t, uint8_t prio)
{
    if (t == NULL || prio == K_PRIO_IDLE || prio > K_PRIO_MAX) {
        return;
    }
    uint32_t key = port_irq_save();
    t->base_prio = prio;
    k_task_apply_prio(t, k_task_deserved_prio(t));
    k_resched();
    port_irq_restore(key);
}

size_t k_task_stack_unused(const k_task_t *t)
{
    size_t words = t->stack_bytes / sizeof(uint32_t);
    size_t i = 1; /* word 0 is the canary */
    while (i < words && t->stack_base[i] == K_STACK_PAINT) {
        i++;
    }
    return (i - 1) * sizeof(uint32_t);
}

k_task_t *k_task_next(k_task_t *prev)
{
    return prev == NULL ? all_tasks : prev->next_all;
}

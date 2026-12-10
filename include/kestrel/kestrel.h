/*
 * Kestrel RTOS - public API.
 *
 * A small preemptive, priority-based real-time kernel for ARM Cortex-M,
 * written from scratch as a study of how kernels such as FreeRTOS and
 * Zephyr work inside.
 *
 * Conventions
 *   - Every object (task, semaphore, mutex, queue) is allocated by the
 *     caller, usually statically. The kernel never calls malloc.
 *   - Priorities: 0 is the idle task, 1..31 are available to the
 *     application, and a larger number means a more urgent task.
 *   - Timeouts are in ticks. K_NO_WAIT polls, K_FOREVER blocks forever.
 *   - Functions return K_OK (0) or a negative error code.
 *   - Non-blocking calls (timeout == K_NO_WAIT) of k_sem_give/take and
 *     k_queue_send/recv are safe to use from interrupt handlers.
 */
#ifndef KESTREL_H
#define KESTREL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "kestrel/config.h"
#include "kestrel/list.h"
#include "kestrel/port.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef uint32_t k_tick_t;

#define K_NO_WAIT ((k_tick_t)0)
#define K_FOREVER ((k_tick_t)0xFFFFFFFFu)

#define K_MS_TO_TICKS(ms) ((k_tick_t)(((uint64_t)(ms) * K_CFG_TICK_HZ) / 1000u))

#define K_PRIO_IDLE 0u
#define K_PRIO_MAX 31u

enum {
    K_OK = 0,
    K_ETIMEOUT = -1,  /* the timeout expired before the event happened */
    K_EAGAIN = -2,    /* resource not available and K_NO_WAIT was given */
    K_EPERM = -3,     /* caller is not allowed (not owner, called in ISR) */
    K_EINVAL = -4,    /* invalid argument */
    K_EDEADLK = -5,   /* locking would deadlock (cycle of mutex owners) */
    K_EOVERFLOW = -6, /* semaphore already at its maximum count */
    K_ELATE = -7,     /* k_sleep_until: the deadline had already passed */
};

typedef enum {
    K_TASK_READY = 0, /* runnable (the running task is also READY) */
    K_TASK_BLOCKED,   /* sleeping or waiting on a kernel object */
    K_TASK_DEAD,      /* returned from its entry function */
} k_task_state_t;

struct k_mutex;

typedef struct k_task {
    void *sp;              /* saved stack pointer: MUST stay the first field */
    k_node_t sched_node;   /* links into a ready queue or the delay list */
    k_node_t event_node;   /* links into the wait queue of an object */
    k_list_t *wait_list;   /* wait queue we are linked into, if any */
    struct k_mutex *blocked_on; /* mutex we wait for (priority inheritance) */
    k_list_t held_mutexes; /* mutexes this task currently owns */
    void *wait_data;       /* queue hand-off buffer while blocked */
    k_tick_t wake_tick;    /* absolute tick of the timeout */
    int wait_result;       /* why we were woken: K_OK or K_ETIMEOUT */
    uint8_t prio;          /* effective priority (may be inherited) */
    uint8_t base_prio;     /* priority assigned by the application */
    uint8_t state;         /* k_task_state_t */
    const char *name;
    uint32_t *stack_base;  /* lowest address of the stack */
    size_t stack_bytes;
    uint32_t run_ticks;    /* ticks during which this task was running */
    uint32_t switches_in;  /* how many times it was switched in */
    struct k_task *next_all; /* registry of every task, for statistics */
    port_tcb_t port;
} k_task_t;

typedef struct k_sem {
    uint32_t count;
    uint32_t max;
    k_list_t waiters;
} k_sem_t;

typedef struct k_mutex {
    k_task_t *owner;
    uint32_t lock_count; /* recursion depth */
    k_list_t waiters;    /* sorted by priority, highest first */
    k_node_t held_node;  /* links into owner->held_mutexes */
} k_mutex_t;

typedef struct k_queue {
    uint8_t *buf;
    size_t item_size;
    size_t capacity;
    size_t count;
    size_t head; /* next item to receive */
    size_t tail; /* next free slot */
    k_list_t senders;
    k_list_t receivers;
} k_queue_t;

/* ---- kernel ---------------------------------------------------------- */

/* Reset all kernel state and create the idle task. Call before anything. */
void k_init(void);

/* Start scheduling. Never returns on hardware (returns on the simulator). */
void k_start(void);

/* Advance time by one tick. Called by the port's tick interrupt.
 * Returns true when a context switch is required. */
bool k_tick(void);

k_tick_t k_ticks(void);
uint32_t k_context_switches(void);

/* ---- tasks ----------------------------------------------------------- */

/* The TCB of a task that has exited (K_TASK_DEAD) may be passed again. */
int k_task_create(k_task_t *t, const char *name, void (*entry)(void *),
                  void *arg, uint8_t prio, void *stack, size_t stack_bytes);

k_task_t *k_task_self(void);

/* Give up the CPU to another ready task of the same priority. */
void k_yield(void);

/* Block the calling task for at least `ticks` ticks. */
void k_sleep(k_tick_t ticks);

/* Drift-free periodic wakeup: *last is advanced by `period`. Returns
 * K_ELATE without blocking when the new deadline is already in the past. */
int k_sleep_until(k_tick_t *last, k_tick_t period);

/* End the calling task. Also reached when the entry function returns. */
void k_task_exit(void);

/* Change the base priority of a task (inherited boosts are preserved). */
void k_task_set_priority(k_task_t *t, uint8_t prio);

/* Bytes at the bottom of the stack that were never written. */
size_t k_task_stack_unused(const k_task_t *t);

/* Iterate over every task: pass NULL to get the first one. */
k_task_t *k_task_next(k_task_t *prev);

/* ---- semaphores ------------------------------------------------------ */

int k_sem_init(k_sem_t *s, uint32_t initial, uint32_t max);
int k_sem_take(k_sem_t *s, k_tick_t timeout);
int k_sem_give(k_sem_t *s);

/* ---- mutexes (recursive, with transitive priority inheritance) ------- */

int k_mutex_init(k_mutex_t *m);
int k_mutex_lock(k_mutex_t *m, k_tick_t timeout);
int k_mutex_unlock(k_mutex_t *m);

/* ---- message queues (copy semantics, fixed-size items) --------------- */

int k_queue_init(k_queue_t *q, void *buffer, size_t item_size, size_t capacity);
int k_queue_send(k_queue_t *q, const void *item, k_tick_t timeout);
int k_queue_recv(k_queue_t *q, void *item, k_tick_t timeout);
size_t k_queue_count(const k_queue_t *q);

/* ---- hooks (weak, override in the application) ----------------------- */

void k_idle_hook(void);
void k_tick_hook(void); /* every tick, interrupt context, kernel locked */
void k_stack_overflow_hook(k_task_t *t);
void k_panic(const char *why);

#ifdef __cplusplus
}
#endif

#endif /* KESTREL_H */

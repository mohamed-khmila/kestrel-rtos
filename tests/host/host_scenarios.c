/*
 * Scenarios that only make sense on the deterministic simulator.
 */
#include "ktest.h"

static k_sem_t isr_sem;

static void isr_body(void *a)
{
    (void)a;
    KT_CHECK(port_in_isr());
    KT_EQ(k_sem_give(&isr_sem), K_OK);            /* wakes the waiter...   */
    kt_mark('i');                                 /* ...but no switch yet  */
    KT_EQ(k_sem_take(&isr_sem, 5), K_EPERM);      /* ISRs cannot block     */
    KT_EQ(k_mutex_lock(NULL, K_NO_WAIT), K_EINVAL);
}

static void isr_waiter(void *a)
{
    (void)a;
    KT_EQ(k_sem_take(&isr_sem, K_FOREVER), K_OK);
    kt_mark('w');
}

static void isr_main(void *a)
{
    (void)a;
    SPAWN(1, "waiter", isr_waiter, NULL, 4);
    k_sim_isr(isr_body, NULL); /* the switch happens on "interrupt exit" */
    kt_mark('m');
    KT_TRACE("iwm");
    ktest_done();
}

KTEST(isr_give_defers_switch)
{
    k_sem_init(&isr_sem, 0, 1);
    SPAWN(0, "main", isr_main, NULL, 1);
}

/* A preempted task keeps its place at the head of its priority level:
 * the tick must not rotate it while a higher task ran. */
static void ts_spin(void *a)
{
    for (int i = 0; i < 3; i++) {
        kt_mark((char)(uintptr_t)a);
        k_sim_tick(); /* a tick arrives while we "compute" */
    }
}

static void ts_end(void *a)
{
    (void)a;
    k_sleep(50);
    KT_TRACE("ababab");
    ktest_done();
}

KTEST(tick_timeslice)
{
    SPAWN(0, "a", ts_spin, (void *)'a', 2);
    SPAWN(1, "b", ts_spin, (void *)'b', 2);
    SPAWN(2, "end", ts_end, NULL, 1);
}

/* When every task is blocked forever the simulator reports K_SIM_IDLE:
 * the host's equivalent of a system-wide deadlock detector. */
static k_sem_t never;

static void stuck(void *a)
{
    (void)a;
    k_sem_take(&never, K_FOREVER);
}

KTEST(deadlock_is_reported)
{
    k_sem_init(&never, 0, 1);
    SPAWN(0, "stuck", stuck, NULL, 3);
}

/* Invalid arguments are rejected without touching kernel state. */
static void inval_main(void *a)
{
    (void)a;
    static uint8_t tiny[64];
    k_task_t t;
    KT_EQ(k_task_create(&t, "x", inval_main, NULL, 0, kt_stacks[1], KT_STACK), K_EINVAL);
    KT_EQ(k_task_create(&t, "x", inval_main, NULL, 32, kt_stacks[1], KT_STACK), K_EINVAL);
    KT_EQ(k_task_create(&t, "x", inval_main, NULL, 3, tiny, sizeof tiny), K_EINVAL);
    KT_EQ(k_sem_init(&never, 2, 1), K_EINVAL);
    KT_EQ(k_queue_init(NULL, tiny, 4, 4), K_EINVAL);
    KT_EQ(k_sleep_until(NULL, 1), K_EINVAL);
    ktest_done();
}

KTEST(invalid_arguments)
{
    SPAWN(0, "main", inval_main, NULL, 2);
}

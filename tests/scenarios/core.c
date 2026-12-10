/*
 * Portable kernel scenarios. Each one runs on the host simulator AND on
 * the Cortex-M3 under QEMU, so the same expectations are checked against
 * both ports.
 *
 * Priorities: a larger number is more urgent. Tasks mark the execution
 * trace with single letters; reading a scenario together with its
 * expected trace is the quickest way to understand the scheduling rule
 * it pins down.
 */
#include "ktest.h"

/* ------------------------------------------------------------------ */
/* Creating a more urgent task preempts the creator immediately.        */

static void poc_hi(void *a)
{
    (void)a;
    kt_mark('H');
}

static void poc_lo(void *a)
{
    (void)a;
    kt_mark('L');
    KT_EQ(SPAWN(1, "hi", poc_hi, NULL, 5), K_OK);
    kt_mark('l'); /* only after "hi" has run to completion */
    KT_TRACE("LHl");
    KT_EQ(T(1)->state, K_TASK_DEAD);
    ktest_done();
}

KTEST(preempt_on_create)
{
    SPAWN(0, "lo", poc_lo, NULL, 2);
}

/* ------------------------------------------------------------------ */
/* Sleeping tasks wake in deadline order, at the exact tick.            */

static void swo_task(void *a)
{
    k_tick_t d = (k_tick_t)(uintptr_t)a;
    k_sleep(d);
    KT_TICKS(k_ticks(), d);
    kt_mark((char)('A' + d / 10 - 1));
    if (d == 30) {
        KT_TRACE("ABC");
        ktest_done();
    }
}

KTEST(sleep_wakeup_order)
{
    SPAWN(0, "c", swo_task, (void *)30, 3);
    SPAWN(1, "a", swo_task, (void *)10, 3);
    SPAWN(2, "b", swo_task, (void *)20, 3);
}

/* ------------------------------------------------------------------ */
/* Semaphores: highest-priority waiter first, FIFO among equals,        */
/* timeouts, polling and the max count.                                 */

static k_sem_t sem;

static void sem_waiter(void *a)
{
    KT_EQ(k_sem_take(&sem, K_FOREVER), K_OK);
    kt_mark((char)(uintptr_t)a);
}

static void sem_main(void *a)
{
    (void)a;
    k_sem_init(&sem, 0, 2);
    /* Each waiter is more urgent than us, runs at once and blocks. */
    SPAWN(1, "w2", sem_waiter, (void *)'c', 2);
    SPAWN(2, "w4", sem_waiter, (void *)'a', 4);
    SPAWN(3, "w4b", sem_waiter, (void *)'b', 4);
    KT_TRACE("");

    k_sem_give(&sem); /* -> w4 (most urgent, first to arrive) */
    k_sem_give(&sem); /* -> w4b */
    k_sem_give(&sem); /* -> w2 */
    KT_TRACE("abc");
    KT_EQ(sem.count, 0); /* direct hand-off never touched the count */

    KT_EQ(k_sem_take(&sem, K_NO_WAIT), K_EAGAIN);
    k_tick_t t0 = k_ticks();
    KT_EQ(k_sem_take(&sem, 5), K_ETIMEOUT);
    KT_TICKS(k_ticks() - t0, 5);

    KT_EQ(k_sem_give(&sem), K_OK);
    KT_EQ(k_sem_give(&sem), K_OK);
    KT_EQ(k_sem_give(&sem), K_EOVERFLOW);
    KT_EQ(k_sem_take(&sem, K_NO_WAIT), K_OK);
    KT_EQ(sem.count, 1);
    ktest_done();
}

KTEST(semaphore)
{
    SPAWN(0, "main", sem_main, NULL, 1);
}

/* ------------------------------------------------------------------ */
/* Queues: FIFO order, full/empty behaviour, blocking hand-off.         */

static k_queue_t q;
static uint32_t q_buf[3];

static void q_consumer(void *a)
{
    (void)a;
    uint32_t v = 0;
    KT_EQ(k_queue_recv(&q, &v, K_FOREVER), K_OK);
    KT_EQ(v, 10);
    /* Receiving freed a slot, the blocked producer's item moved in and
     * the producer (more urgent) preempted us before we got here. */
    kt_mark('c');
    for (uint32_t want = 20; want <= 40; want += 10) {
        KT_EQ(k_queue_recv(&q, &v, K_NO_WAIT), K_OK);
        KT_EQ(v, want);
    }
    KT_EQ(k_queue_recv(&q, &v, K_NO_WAIT), K_EAGAIN);
    KT_EQ(k_queue_recv(&q, &v, 3), K_ETIMEOUT);
    KT_EQ(k_queue_recv(&q, &v, K_FOREVER), K_OK); /* hand-off from producer */
    KT_EQ(v, 99);
    kt_mark('d');
    KT_TRACE("Mcd");
    ktest_done();
}

static void q_producer(void *a)
{
    (void)a;
    k_queue_init(&q, q_buf, sizeof(uint32_t), 3);
    uint32_t v;
    v = 10; KT_EQ(k_queue_send(&q, &v, K_NO_WAIT), K_OK);
    v = 20; KT_EQ(k_queue_send(&q, &v, K_NO_WAIT), K_OK);
    v = 30; KT_EQ(k_queue_send(&q, &v, K_NO_WAIT), K_OK);
    v = 40; KT_EQ(k_queue_send(&q, &v, K_NO_WAIT), K_EAGAIN);
    KT_EQ(k_queue_count(&q), 3);

    SPAWN(1, "cons", q_consumer, NULL, 1); /* less urgent: waits */
    KT_EQ(k_queue_send(&q, &v, K_FOREVER), K_OK); /* blocks until a slot frees */
    kt_mark('M');
    KT_EQ(k_queue_count(&q), 3);
    k_sleep(5); /* consumer drains, then times out at tick 3 and blocks */
    v = 99;
    KT_EQ(k_queue_send(&q, &v, K_NO_WAIT), K_OK); /* straight to consumer */
    KT_EQ(k_queue_count(&q), 0);
}

KTEST(queue)
{
    SPAWN(0, "prod", q_producer, NULL, 2);
}

/* ------------------------------------------------------------------ */
/* Priority inheritance: the owner runs at the waiter's priority, so a  */
/* medium task cannot cause unbounded priority inversion.               */

static k_mutex_t m1, m2;

static void pi_high(void *a)
{
    (void)a;
    kt_mark('h');
    KT_EQ(k_mutex_lock(&m1, K_FOREVER), K_OK);
    kt_mark('H');
    KT_CHECK(m1.owner == T(1));
    k_mutex_unlock(&m1);
}

static void pi_mid(void *a)
{
    (void)a;
    kt_mark('m');
}

static void pi_low(void *a)
{
    (void)a;
    k_mutex_lock(&m1, K_FOREVER);
    SPAWN(1, "high", pi_high, NULL, 5); /* runs, blocks on m1 */
    KT_EQ(T(0)->prio, 5);               /* we inherited its priority */
    KT_EQ(T(0)->base_prio, 1);
    SPAWN(2, "mid", pi_mid, NULL, 3);   /* cannot preempt us now */
    kt_mark('L');
    k_mutex_unlock(&m1);                /* high runs, then mid */
    kt_mark('l');
    KT_EQ(T(0)->prio, 1);
    KT_TRACE("hLHml");
    ktest_done();
}

KTEST(mutex_priority_inheritance)
{
    k_mutex_init(&m1);
    SPAWN(0, "low", pi_low, NULL, 1);
}

/* ------------------------------------------------------------------ */
/* Transitive inheritance: H waits on M2 held by Mid, which waits on    */
/* M1 held by L. L must run at H's priority.                            */

static void chain_high(void *a)
{
    (void)a;
    KT_EQ(k_mutex_lock(&m2, K_FOREVER), K_OK);
    kt_mark('H');
    k_mutex_unlock(&m2);
}

static void chain_mid(void *a)
{
    (void)a;
    k_mutex_lock(&m2, K_FOREVER);
    KT_EQ(k_mutex_lock(&m1, K_FOREVER), K_OK); /* blocks: L owns m1 */
    kt_mark('M');
    KT_EQ(T(1)->prio, 6); /* H still waits on m2, which we hold */
    k_mutex_unlock(&m1);
    k_mutex_unlock(&m2);  /* H takes over immediately */
    KT_EQ(T(1)->prio, 3);
}

static void chain_low(void *a)
{
    (void)a;
    k_mutex_lock(&m1, K_FOREVER);
    SPAWN(1, "mid", chain_mid, NULL, 3);
    KT_EQ(T(0)->prio, 3);
    SPAWN(2, "high", chain_high, NULL, 6);
    KT_EQ(T(1)->prio, 6);
    KT_EQ(T(0)->prio, 6); /* boost travelled two hops */
    k_mutex_unlock(&m1);
    kt_mark('L');
    KT_EQ(T(0)->prio, 1);
    KT_TRACE("MHL");
    ktest_done();
}

KTEST(mutex_inheritance_chain)
{
    k_mutex_init(&m1);
    k_mutex_init(&m2);
    SPAWN(0, "low", chain_low, NULL, 1);
}

/* ------------------------------------------------------------------ */
/* A waiter that times out takes its priority boost back with it.       */

static void pit_high(void *a)
{
    (void)a;
    KT_EQ(k_mutex_lock(&m1, 10), K_ETIMEOUT);
    KT_TICKS(k_ticks(), 10);
    KT_EQ(T(0)->prio, 1); /* the sleeping owner lost the boost */
    kt_mark('t');
}

static void pit_low(void *a)
{
    (void)a;
    k_mutex_lock(&m1, K_FOREVER);
    SPAWN(1, "high", pit_high, NULL, 5);
    KT_EQ(T(0)->prio, 5);
    k_sleep(20);
    KT_TRACE("t");
    KT_EQ(k_mutex_unlock(&m1), K_OK);
    KT_CHECK(m1.owner == NULL);
    ktest_done();
}

KTEST(mutex_timeout_drops_boost)
{
    k_mutex_init(&m1);
    SPAWN(0, "low", pit_low, NULL, 1);
}

/* ------------------------------------------------------------------ */
/* Recursion and ownership rules.                                       */

static void own_other(void *a)
{
    (void)a;
    KT_EQ(k_mutex_lock(&m1, K_NO_WAIT), K_EAGAIN);
    KT_EQ(k_mutex_unlock(&m1), K_EPERM); /* not the owner */
    kt_mark('o');
}

static void own_main(void *a)
{
    (void)a;
    KT_EQ(k_mutex_lock(&m1, K_FOREVER), K_OK);
    KT_EQ(k_mutex_lock(&m1, K_FOREVER), K_OK); /* recursive */
    KT_EQ(m1.lock_count, 2);
    KT_EQ(k_mutex_unlock(&m1), K_OK);
    KT_CHECK(m1.owner == T(0));
    SPAWN(1, "other", own_other, NULL, 3);
    KT_TRACE("o");
    KT_EQ(k_mutex_unlock(&m1), K_OK);
    KT_CHECK(m1.owner == NULL);
    KT_EQ(k_mutex_unlock(&m1), K_EPERM);
    ktest_done();
}

KTEST(mutex_recursion_and_ownership)
{
    k_mutex_init(&m1);
    SPAWN(0, "main", own_main, NULL, 2);
}

/* ------------------------------------------------------------------ */
/* A lock that would close a cycle reports K_EDEADLK instead of hanging. */

static void dl_b(void *a)
{
    (void)a;
    k_mutex_lock(&m2, K_FOREVER);
    KT_EQ(k_mutex_lock(&m1, K_FOREVER), K_OK); /* waits for A */
    kt_mark('B');
    k_mutex_unlock(&m1);
    k_mutex_unlock(&m2);
}

static void dl_a(void *a)
{
    (void)a;
    k_mutex_lock(&m1, K_FOREVER);
    SPAWN(1, "b", dl_b, NULL, 3);
    KT_EQ(k_mutex_lock(&m2, K_FOREVER), K_EDEADLK); /* A->m2->B->m1->A */
    k_mutex_unlock(&m1);
    KT_TRACE("B");
    ktest_done();
}

KTEST(mutex_deadlock_detection)
{
    k_mutex_init(&m1);
    k_mutex_init(&m2);
    SPAWN(0, "a", dl_a, NULL, 2);
}

/* ------------------------------------------------------------------ */
/* k_sleep_until keeps a fixed period however long the work takes.      */

static void periodic(void *a)
{
    (void)a;
    k_tick_t last = k_ticks();
    for (int i = 1; i <= 5; i++) {
        KT_EQ(k_sleep_until(&last, 10), K_OK);
        KT_TICKS(k_ticks(), 10 * i);
        k_sleep((k_tick_t)i); /* "work" of varying length */
    }
    last = k_ticks() - 20; /* pretend we overslept */
    KT_EQ(k_sleep_until(&last, 10), K_ELATE);
    ktest_done();
}

KTEST(periodic_sleep_until)
{
    SPAWN(0, "per", periodic, NULL, 2);
}

/* ------------------------------------------------------------------ */
/* Changing priorities at run time.                                     */

static void sp_x(void *a)
{
    (void)a;
    kt_mark('x');
}

static void sp_y(void *a)
{
    (void)a;
    kt_mark('y');
}

static void sp_main(void *a)
{
    (void)a;
    SPAWN(1, "x", sp_x, NULL, 1);
    kt_mark('1');
    k_task_set_priority(T(1), 5); /* x now outranks us: runs at once */
    kt_mark('2');
    SPAWN(2, "y", sp_y, NULL, 2);  /* same priority as us: waits */
    kt_mark('3');
    k_task_set_priority(k_task_self(), 1); /* step down: y runs */
    kt_mark('4');
    KT_TRACE("1x23y4");
    ktest_done();
}

KTEST(set_priority)
{
    SPAWN(0, "main", sp_main, NULL, 2);
}

/* ------------------------------------------------------------------ */
/* Round robin between equal priorities via k_yield.                    */

static void rr_task(void *a)
{
    for (int i = 0; i < 3; i++) {
        kt_mark((char)(uintptr_t)a);
        k_yield();
    }
    if ((char)(uintptr_t)a == 'c') {
        KT_TRACE("abcabcabc");
        ktest_done();
    }
}

KTEST(yield_round_robin)
{
    SPAWN(0, "a", rr_task, (void *)'a', 3);
    SPAWN(1, "b", rr_task, (void *)'b', 3);
    SPAWN(2, "c", rr_task, (void *)'c', 3);
}

/* ------------------------------------------------------------------ */
/* The TCB of a finished task can be reused; a live one cannot.         */

static void reuse_child(void *a)
{
    (void)a;
    kt_mark('x');
}

static void reuse_main(void *a)
{
    (void)a;
    KT_EQ(SPAWN(1, "child", reuse_child, NULL, 3), K_OK);
    KT_EQ(T(1)->state, K_TASK_DEAD);
    KT_EQ(SPAWN(1, "child", reuse_child, NULL, 3), K_OK);
    KT_EQ(SPAWN(0, "main", reuse_child, NULL, 3), K_EINVAL); /* we are alive */
    KT_TRACE("xx");
    int n = 0;
    for (k_task_t *t = k_task_next(NULL); t != NULL; t = k_task_next(t)) {
        n++;
    }
    KT_EQ(n, 3); /* idle, main, child: no duplicate registry entry */
    ktest_done();
}

KTEST(task_reuse)
{
    SPAWN(0, "main", reuse_main, NULL, 2);
}

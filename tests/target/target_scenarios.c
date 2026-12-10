/*
 * Scenarios that need real preemption: a hardware timer interrupting
 * code that never yields, and genuine NVIC interrupts.
 */
#include "bsp.h"
#include "ktest.h"

/* ------------------------------------------------------------------ */
/* Two equal-priority tasks that never yield still share the CPU,       */
/* because SysTick rotates them every tick.                             */

static volatile uint32_t spins[2];

static void spinner(void *a)
{
    volatile uint32_t *c = a;
    for (;;) {
        (*c)++;
    }
}

static void ts_judge(void *a)
{
    (void)a;
    k_sleep(100);
    kprintf("spinner A=%u B=%u switches=%u\n", (unsigned)spins[0], (unsigned)spins[1],
            (unsigned)k_context_switches());
    KT_CHECK(spins[0] > 0);
    KT_CHECK(spins[1] > 0);
    KT_CHECK(T(0)->run_ticks > 20 && T(1)->run_ticks > 20);
    KT_CHECK(k_context_switches() >= 50);
    ktest_done();
}

KTEST(timeslice_preemption)
{
    SPAWN(0, "spinA", spinner, (void *)&spins[0], 2);
    SPAWN(1, "spinB", spinner, (void *)&spins[1], 2);
    SPAWN(2, "judge", ts_judge, NULL, 3);
}

/* ------------------------------------------------------------------ */
/* A sleeping high-priority task preempts a spinning low one on time.   */

static void tp_high(void *a)
{
    (void)a;
    for (k_tick_t i = 1; i <= 5; i++) {
        k_sleep(10);
        KT_TICKS(k_ticks(), 10 * i);
        kt_mark('H');
    }
    KT_TRACE("HHHHH");
    KT_CHECK(spins[0] > 0); /* the spinner really did run in between */
    ktest_done();
}

KTEST(tick_preempts_spinner)
{
    SPAWN(0, "spin", spinner, (void *)&spins[0], 1);
    SPAWN(1, "high", tp_high, NULL, 4);
}

/* ------------------------------------------------------------------ */
/* A real NVIC interrupt gives a semaphore; the waiting task runs as    */
/* soon as the handler returns (PendSV tail-chains after the ISR).      */

static k_sem_t irq_sem;
static volatile int isr_count;
static volatile int isr_blocking_rc;

void IRQ0_Handler(void)
{
    isr_count++;
    isr_blocking_rc = k_sem_take(&irq_sem, 10); /* must refuse to block */
    k_sem_give(&irq_sem);
    kt_mark('i');
}

static void irq_waiter(void *a)
{
    (void)a;
    for (int i = 0; i < 3; i++) {
        KT_EQ(k_sem_take(&irq_sem, K_FOREVER), K_OK);
        kt_mark('w');
    }
}

static void irq_main(void *a)
{
    (void)a;
    bsp_irq_enable(0, 0x80); /* kernel-aware priority (>= K_PORT_BASEPRI) */
    for (int i = 0; i < 3; i++) {
        bsp_irq_trigger(0);
        kt_mark('m');
    }
    KT_EQ(isr_count, 3);
    KT_EQ(isr_blocking_rc, K_EPERM);
    KT_TRACE("iwmiwmiwm");
    ktest_done();
}

KTEST(isr_gives_semaphore)
{
    k_sem_init(&irq_sem, 0, 1);
    SPAWN(0, "main", irq_main, NULL, 1);
    SPAWN(1, "waiter", irq_waiter, NULL, 3);
}

/* ------------------------------------------------------------------ */
/* Stack high-water marks and canary-based overflow detection.          */

static bool expect_overflow;

void k_stack_overflow_hook(k_task_t *t)
{
    if (expect_overflow && t == T(1)) {
        kprintf("overflow detected in '%s'\n", t->name);
        ktest_done();
    }
    k_panic("unexpected stack overflow");
}

static uint32_t burn(uint32_t depth)
{
    volatile uint32_t pad[16];
    for (uint32_t i = 0; i < 16; i++) {
        pad[i] = depth + i;
    }
    return depth == 0 ? pad[3] : burn(depth - 1) + pad[5];
}

static void smasher(void *a)
{
    (void)a;
    /* Simulate an overflow reaching the bottom of the stack. */
    T(1)->stack_base[0] = 0;
    k_yield();
    k_sleep(1); /* switching out triggers the check */
    k_panic("overflow went unnoticed");
}

static void sw_main(void *a)
{
    (void)a;
    size_t before = k_task_stack_unused(T(0));
    (void)burn(8);
    size_t after = k_task_stack_unused(T(0));
    kprintf("unused stack: before=%u after=%u of %u\n", (unsigned)before, (unsigned)after,
            (unsigned)T(0)->stack_bytes);
    KT_CHECK(after < before);
    KT_CHECK(after > 0);
    if (ktest_failures() != 0) {
        ktest_done();
    }
    expect_overflow = true;
    SPAWN(1, "smasher", smasher, NULL, 3);
    k_sleep(10);
    k_panic("not reached");
}

KTEST(stack_watermark)
{
    SPAWN(0, "main", sw_main, NULL, 2);
}

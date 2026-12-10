/*
 * ktest - a tiny test harness that runs unchanged on the host simulator
 * and on the Cortex-M3 target under QEMU.
 *
 * A scenario is a function that creates tasks. The runner calls k_init(),
 * the scenario, then k_start(). Tasks check expectations with the KT_*
 * macros and one of them finally calls ktest_done().
 */
#ifndef KTEST_H
#define KTEST_H

#include <stdbool.h>

#include "kestrel/kestrel.h"
#include "kprintf.h"

/* Tick tolerance: the simulator is exact; real hardware (and QEMU) may
 * let one tick slip between two statements. */
#ifdef KTEST_HOST
#define KT_TICK_TOL 0
#else
#define KT_TICK_TOL 1
#endif

#define KT_STACK 1024
#define KT_MAX_TASKS 6

/* Shared pools so that every scenario can use tasks T(0)..T(5). */
extern k_task_t kt_tasks[KT_MAX_TASKS];
extern uint8_t kt_stacks[KT_MAX_TASKS][KT_STACK];
#define T(i) (&kt_tasks[i])
#define SPAWN(i, name, fn, arg, prio) \
    k_task_create(T(i), (name), (fn), (arg), (prio), kt_stacks[i], KT_STACK)

typedef struct {
    const char *name;
    void (*setup)(void);
} ktest_case_t;

#define KTEST(name_)                                                    \
    static void kt_setup_##name_(void);                                 \
    const ktest_case_t ktest_##name_ = {#name_, kt_setup_##name_};      \
    static void kt_setup_##name_(void)

void kt_check(bool ok, const char *expr, const char *file, int line);
void kt_check_eq(long a, long b, const char *ea, const char *eb, const char *file, int line);
void kt_check_near(long a, long b, long tol, const char *ea, const char *eb,
                   const char *file, int line);
void kt_check_str(const char *a, const char *b, const char *ea, const char *file, int line);

#define KT_CHECK(c) kt_check((c), #c, __FILE__, __LINE__)
#define KT_EQ(a, b) kt_check_eq((long)(a), (long)(b), #a, #b, __FILE__, __LINE__)
#define KT_NEAR(a, b, tol) kt_check_near((long)(a), (long)(b), (tol), #a, #b, __FILE__, __LINE__)
#define KT_TICKS(a, b) KT_NEAR(a, b, KT_TICK_TOL)

/* Execution trace: tasks append marks, the test compares the sequence. */
void kt_mark(char c);
const char *kt_trace(void);
#define KT_TRACE(expected) kt_check_str(kt_trace(), (expected), "trace", __FILE__, __LINE__)

/* Finish the running scenario. */
void ktest_done(void);

/* Runner side. */
void ktest_reset(void);
int ktest_failures(void);
bool ktest_finished(void);

#endif

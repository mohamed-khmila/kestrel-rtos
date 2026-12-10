#include "ktest.h"

k_task_t kt_tasks[KT_MAX_TASKS];
uint8_t kt_stacks[KT_MAX_TASKS][KT_STACK] __attribute__((aligned(8)));

static int failures;
static bool finished;
static char trace[128];
static unsigned trace_len;

static int str_eq(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

void kt_check(bool ok, const char *expr, const char *file, int line)
{
    if (!ok) {
        failures++;
        kprintf("    FAIL %s:%d: %s\n", file, line, expr);
    }
}

void kt_check_eq(long a, long b, const char *ea, const char *eb, const char *file, int line)
{
    if (a != b) {
        failures++;
        kprintf("    FAIL %s:%d: %s == %s (%ld vs %ld)\n", file, line, ea, eb, a, b);
    }
}

void kt_check_near(long a, long b, long tol, const char *ea, const char *eb,
                   const char *file, int line)
{
    long d = a - b;
    if (d < -tol || d > tol) {
        failures++;
        kprintf("    FAIL %s:%d: %s ~= %s (%ld vs %ld, tol %ld)\n", file, line, ea, eb, a, b,
                tol);
    }
}

void kt_check_str(const char *a, const char *b, const char *ea, const char *file, int line)
{
    if (!str_eq(a, b)) {
        failures++;
        kprintf("    FAIL %s:%d: %s \"%s\" expected \"%s\"\n", file, line, ea, a, b);
    }
}

void kt_mark(char c)
{
    if (trace_len < sizeof trace - 1) {
        trace[trace_len++] = c;
        trace[trace_len] = 0;
    }
}

const char *kt_trace(void)
{
    return trace;
}

void ktest_reset(void)
{
    failures = 0;
    finished = false;
    trace_len = 0;
    trace[0] = 0;
}

int ktest_failures(void)
{
    return failures;
}

bool ktest_finished(void)
{
    return finished;
}

#ifdef KTEST_HOST
void ktest_done(void)
{
    finished = true;
    k_sim_stop();
}
#else
#include "bsp.h"
void ktest_done(void)
{
    finished = true;
    kprintf("%s\n", failures == 0 ? "PASS" : "FAIL");
    bsp_exit(failures == 0 ? 0 : 1);
}
#endif

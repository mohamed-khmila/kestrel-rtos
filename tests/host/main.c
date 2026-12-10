/*
 * Host test runner: runs every scenario on the POSIX simulator.
 */
#include <stdio.h>
#include <string.h>

#include "../scenarios/list.h"
#include "ktest.h"

void kputc(char c)
{
    putchar(c);
}

void k_panic(const char *why)
{
    printf("    PANIC: %s\n", why);
    kt_check(false, why, "k_panic", 0);
    k_sim_stop();
}

int test_list(void);

#define DECLARE(n) extern const ktest_case_t ktest_##n;
KTEST_PORTABLE(DECLARE)
DECLARE(isr_give_defers_switch)
DECLARE(tick_timeslice)
DECLARE(invalid_arguments)
DECLARE(deadlock_is_reported)

#define ENTRY(n) &ktest_##n,
static const ktest_case_t *const cases[] = {
    KTEST_PORTABLE(ENTRY) ENTRY(isr_give_defers_switch) ENTRY(tick_timeslice)
        ENTRY(invalid_arguments)};

static int run(const ktest_case_t *tc, k_sim_result_t expect)
{
    ktest_reset();
    k_init();
    k_sim_set_tick_limit(100000);
    tc->setup();
    k_start();
    bool ok = ktest_failures() == 0 && k_sim_result() == expect;
    if (expect == K_SIM_STOPPED && !ktest_finished()) {
        ok = false;
    }
    printf("[%s] %s (ticks=%u, switches=%u)\n", ok ? "PASS" : "FAIL", tc->name,
           (unsigned)k_ticks(), (unsigned)k_context_switches());
    return ok ? 0 : 1;
}

int main(int argc, char **argv)
{
    int failed = 0;
    const char *only = argc > 1 ? argv[1] : NULL;

    if (only == NULL || strcmp(only, "list") == 0) {
        int f = test_list();
        printf("[%s] list\n", f == 0 ? "PASS" : "FAIL");
        failed += f != 0;
    }
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        if (only == NULL || strcmp(only, cases[i]->name) == 0) {
            failed += run(cases[i], K_SIM_STOPPED);
        }
    }
    if (only == NULL || strcmp(only, "deadlock_is_reported") == 0) {
        failed += run(&ktest_deadlock_is_reported, K_SIM_IDLE);
    }
    printf("\n%s: %d failure(s)\n", failed ? "FAILED" : "OK", failed);
    return failed ? 1 : 0;
}

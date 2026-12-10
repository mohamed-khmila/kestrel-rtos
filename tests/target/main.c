/*
 * Target test runner: one scenario per firmware image (selected with
 * -DKTEST_ONLY=ktest_<name>), because on hardware k_start() never returns.
 */
#include "bsp.h"
#include "ktest.h"

extern const ktest_case_t KTEST_ONLY;

void k_panic(const char *why)
{
    kprintf("PANIC: %s\nFAIL\n", why);
    bsp_exit(1);
}

int main(void)
{
    ktest_reset();
    kprintf("== %s\n", KTEST_ONLY.name);
    k_init();
    KTEST_ONLY.setup();
    k_start();
    return 1; /* unreachable */
}

/*
 * Pathfinder: priority inversion, reproduced and fixed, in QEMU.
 *
 * In July 1997 the Mars Pathfinder lander kept resetting itself. Three
 * tasks shared an "information bus" protected by a lock:
 *
 *   bus_mgmt  high priority, must grab the bus within a deadline
 *   comms     medium priority, long-running, never touches the bus
 *   meteo     low priority, holds the bus briefly to publish data
 *
 * When comms preempted meteo while meteo held the bus, bus_mgmt was stuck
 * behind a task it did not even interact with, missed its deadline, and a
 * watchdog reset the spacecraft. The fix, uploaded from Earth, was to
 * enable priority inheritance on that lock.
 *
 * This program runs the same three tasks twice:
 *   phase 1: the bus is guarded by a binary semaphore (no inheritance)
 *   phase 2: the bus is guarded by a k_mutex (priority inheritance)
 * and prints a per-tick Gantt chart of who ran, recorded by the tick hook.
 */
#include "bsp.h"
#include "kestrel/kestrel.h"
#include "kprintf.h"

#define STACK 1024
#define CHART 72         /* ticks shown in the chart */
#define DEADLINE 10      /* bus_mgmt must get the bus within this many ticks */
#define METEO_WORK 6     /* CPU ticks meteo needs while holding the bus */
#define COMMS_WORK 50    /* CPU ticks of the medium-priority hog */

enum { BUS_MGMT, COMMS, METEO, NTASKS };

static k_task_t tasks[NTASKS], ctrl_task;
static uint8_t stacks[NTASKS][STACK] __attribute__((aligned(8)));
static uint8_t ctrl_stack[STACK] __attribute__((aligned(8)));

static k_sem_t bus_sem;
static k_mutex_t bus_mutex;
static bool use_mutex;

static k_sem_t phase_done;
static volatile k_tick_t phase_start;
static volatile bool bus_waiting;
static k_tick_t wait_ticks;

/* chart[task][tick]: '#' running, 'w' waiting for the bus, ' ' otherwise */
static char chart[NTASKS][CHART + 1];

void kputc(char c);

static void bus_lock(void)
{
    if (use_mutex) {
        k_mutex_lock(&bus_mutex, K_FOREVER);
    } else {
        k_sem_take(&bus_sem, K_FOREVER);
    }
}

static void bus_unlock(void)
{
    if (use_mutex) {
        k_mutex_unlock(&bus_mutex);
    } else {
        k_sem_give(&bus_sem);
    }
}

/* Burn `n` ticks of *CPU time* (not wall time): progress only happens
 * while this task actually runs, exactly like real computation. */
static void compute(k_tick_t n)
{
    /* run_ticks is advanced by the tick interrupt behind our back. */
    volatile uint32_t *cpu = &k_task_self()->run_ticks;
    uint32_t start = *cpu;
    while (*cpu - start < n) {
    }
}

void k_tick_hook(void)
{
    k_tick_t rel = k_ticks() - phase_start;
    if (rel >= CHART) {
        return;
    }
    k_task_t *cur = k_task_self();
    for (int i = 0; i < NTASKS; i++) {
        if (cur == &tasks[i]) {
            chart[i][rel] = '#';
        }
    }
    if (bus_waiting) {
        chart[BUS_MGMT][rel] = 'w';
    }
}

static void meteo(void *a)
{
    (void)a;
    bus_lock();
    compute(METEO_WORK);
    bus_unlock();
}

static void comms(void *a)
{
    (void)a;
    k_sleep(2); /* arrives while meteo holds the bus */
    compute(COMMS_WORK);
}

static void bus_mgmt(void *a)
{
    (void)a;
    k_sleep(1); /* meteo grabs the bus first */
    k_tick_t t0 = k_ticks();
    bus_waiting = true;
    bus_lock();
    bus_waiting = false;
    wait_ticks = k_ticks() - t0;
    compute(1);
    bus_unlock();
    k_sem_give(&phase_done);
}

static void print_chart(void)
{
    static const char *const names[NTASKS] = {"bus_mgmt (hi)", "comms    (mid)",
                                              "meteo    (lo)"};
    kprintf("  tick            ");
    for (int t = 0; t < CHART; t += 10) {
        kprintf("%-10d", t);
    }
    kprintf("\n");
    for (int i = 0; i < NTASKS; i++) {
        kprintf("  %-15s|%s|\n", names[i], chart[i]);
    }
}

static bool run_phase(bool mutex)
{
    use_mutex = mutex;
    for (int i = 0; i < NTASKS; i++) {
        for (int t = 0; t < CHART; t++) {
            chart[i][t] = ' ';
        }
        chart[i][CHART] = 0;
    }
    k_sem_init(&bus_sem, 1, 1);
    k_mutex_init(&bus_mutex);
    wait_ticks = 0;

    kprintf("\n=== Phase %d: bus guarded by %s ===\n", mutex ? 2 : 1,
            mutex ? "k_mutex (priority inheritance)"
                  : "a binary semaphore (no inheritance)");

    phase_start = k_ticks() + 1;
    k_sleep(1); /* align the phase on a tick boundary */
    k_task_create(&tasks[METEO], "meteo", meteo, NULL, 1, stacks[METEO], STACK);
    k_task_create(&tasks[COMMS], "comms", comms, NULL, 2, stacks[COMMS], STACK);
    k_task_create(&tasks[BUS_MGMT], "bus_mgmt", bus_mgmt, NULL, 3, stacks[BUS_MGMT], STACK);

    k_sem_take(&phase_done, K_FOREVER);
    k_sleep(CHART); /* let comms finish and the chart fill up */
    print_chart();

    bool ok = wait_ticks <= DEADLINE;
    kprintf("  bus_mgmt waited %u ticks for the bus (deadline %u): %s\n", (unsigned)wait_ticks,
            (unsigned)DEADLINE,
            ok ? "deadline met"
               : "DEADLINE MISSED -> on Pathfinder, the watchdog reset the lander");
    return ok;
}

static void controller(void *a)
{
    (void)a;
    kprintf("Kestrel RTOS - Mars Pathfinder priority inversion demo\n");
    kprintf("Legend: # running, w bus_mgmt blocked waiting for the bus\n");
    bool p1 = run_phase(false);
    bool p2 = run_phase(true);
    kprintf("\ncontext switches: %u\n", (unsigned)k_context_switches());
    /* Expected outcome: inversion without inheritance, fixed with it. */
    bool as_expected = !p1 && p2;
    kprintf("%s\n", as_expected ? "RESULT: inversion reproduced and fixed"
                                : "RESULT: unexpected timing");
    bsp_exit(as_expected ? 0 : 1);
}

void k_panic(const char *why)
{
    kprintf("PANIC: %s\n", why);
    bsp_exit(1);
}

int main(void)
{
    k_init();
    k_sem_init(&phase_done, 0, 1);
    k_task_create(&ctrl_task, "ctrl", controller, NULL, 10, ctrl_stack, STACK);
    k_start();
    return 1;
}

# Kestrel RTOS

[![CI](https://github.com/mohamed-khmila/kestrel-rtos/actions/workflows/ci.yml/badge.svg)](https://github.com/mohamed-khmila/kestrel-rtos/actions/workflows/ci.yml)
![C11](https://img.shields.io/badge/C-11-blue)
![Cortex-M3](https://img.shields.io/badge/ARM-Cortex--M3-0091BD)
![Kernel size](https://img.shields.io/badge/kernel-3.4%20KB%20flash-success)
![License: MIT](https://img.shields.io/badge/license-MIT-lightgrey)

**A preemptive real-time kernel for ARM Cortex-M, written from scratch to understand, line by line, what FreeRTOS does for us.**

Kestrel is a small, fully static, priority-based RTOS. It has hand-written context switching in assembly, an O(1) scheduler, semaphores, message queues, and recursive mutexes with *transitive* priority inheritance and deadlock detection. It runs on a real Cortex-M3 (the TI LM3S6965, emulated by QEMU, so you need no hardware), and on a deterministic host simulator that lets the test suite assert exact scheduling traces.

```
$ make run-demo
=== Phase 1: bus guarded by a binary semaphore (no inheritance) ===
  tick            0         10        20        30        40        50        60        70
  bus_mgmt (hi)  |  wwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwww#              |
  comms    (mid) |   ##################################################                   |
  meteo    (lo)  | ##                                                  ####               |
  bus_mgmt waited 55 ticks for the bus (deadline 10): DEADLINE MISSED -> on Pathfinder, the watchdog reset the lander

=== Phase 2: bus guarded by k_mutex (priority inheritance) ===
  tick            0         10        20        30        40        50        60        70
  bus_mgmt (hi)  |  wwwww#                                                                |
  comms    (mid) |        ##################################################              |
  meteo    (lo)  | ######                                                                 |
  bus_mgmt waited 5 ticks for the bus (deadline 10): deadline met
```

That output is the 1997 Mars Pathfinder bug, reproduced on an emulated microcontroller and then fixed by the kernel's mutex. The rest of this README explains how.

---

## Table of contents

1. [Why build an RTOS from scratch?](#why-build-an-rtos-from-scratch)
2. [Quick start](#quick-start)
3. [Features at a glance](#features-at-a-glance)
4. [Architecture](#architecture)
5. [How a context switch actually happens](#how-a-context-switch-actually-happens)
6. [The scheduler](#the-scheduler)
7. [Synchronisation primitives](#synchronisation-primitives)
8. [Priority inheritance and the Pathfinder demo](#priority-inheritance-and-the-pathfinder-demo)
9. [Testing strategy](#testing-strategy)
10. [Design decisions and trade-offs](#design-decisions-and-trade-offs)
11. [Comparison with FreeRTOS](#comparison-with-freertos)
12. [API reference](#api-reference)
13. [Repository layout](#repository-layout)
14. [Limitations and future work](#limitations-and-future-work)
15. [References](#references)

---

## Why build an RTOS from scratch?

Most embedded engineers use an RTOS every day and treat it, reasonably enough, as a black box: you call `xQueueSend`, and somehow the right task wakes up. The trouble is that the interesting bugs live precisely inside that box. A task that "randomly" misses its deadline, a HardFault that only happens under load, a system that freezes when two tasks lock two mutexes in a different order: each of these is much easier to diagnose once you know what the kernel is doing on your behalf.

Kestrel is the result of opening the box. It deliberately mirrors the problems that FreeRTOS solves (preemption, blocking with timeouts, safe hand-off between interrupts and tasks, priority inversion), while being an independent implementation with its own design choices, which are documented and justified below. None of its source is derived from FreeRTOS; the comparison section explains where the two agree and where Kestrel takes a different road.

## Quick start

You need a host C compiler for the simulator, and the ARM GNU toolchain plus QEMU for the target.

```bash
# Ubuntu / Debian
sudo apt-get install gcc-arm-none-eabi qemu-system-arm

make test-host   # 17 scenarios + list unit tests on the simulator (UBSan on)
make test-qemu   # 17 firmware images on an emulated Cortex-M3
make run-demo    # the Mars Pathfinder priority-inversion demo
make size        # kernel footprint
```

A minimal application looks like this:

```c
#include "kestrel/kestrel.h"

static k_task_t producer_task, consumer_task;
static uint8_t producer_stack[1024], consumer_stack[1024];

static k_queue_t readings;
static int16_t readings_buf[8];            /* room for 8 samples */

static void producer(void *arg)
{
    k_tick_t last = k_ticks();
    for (;;) {
        int16_t sample = read_temperature();
        k_queue_send(&readings, &sample, K_FOREVER);
        k_sleep_until(&last, K_MS_TO_TICKS(100));   /* exactly 10 Hz, no drift */
    }
}

static void consumer(void *arg)
{
    int16_t sample;
    for (;;) {
        if (k_queue_recv(&readings, &sample, K_MS_TO_TICKS(500)) == K_ETIMEOUT) {
            report_sensor_silent();                  /* nothing for half a second */
            continue;
        }
        log_sample(sample);
    }
}

int main(void)
{
    k_init();
    k_queue_init(&readings, readings_buf, sizeof readings_buf[0], 8);
    k_task_create(&producer_task, "producer", producer, NULL, 3,
                  producer_stack, sizeof producer_stack);
    k_task_create(&consumer_task, "consumer", consumer, NULL, 2,
                  consumer_stack, sizeof consumer_stack);
    k_start();                                       /* never returns */
}
```

Notice that nothing is allocated at run time: every task, stack and queue buffer is an ordinary static variable whose size the linker checks at build time.

## Features at a glance

| Area | What Kestrel provides |
|---|---|
| Scheduling | Fully preemptive, 32 priority levels, O(1) selection with a bitmap and `CLZ`, round-robin time slicing among equal priorities |
| Time | 1 kHz tick (configurable), `k_sleep`, drift-free `k_sleep_until`, wrap-safe 32-bit tick arithmetic, timeouts on every blocking call |
| Semaphores | Counting and binary, with direct hand-off to the woken task |
| Mutexes | Recursive, ownership-checked, **transitive priority inheritance**, timeouts that correctly withdraw a boost, **deadlock detection** (`K_EDEADLK`) |
| Queues | Fixed-size items with copy semantics, blocking on full and empty, direct hand-off to blocked receivers |
| Interrupts | One API for tasks and ISRs (non-blocking calls are ISR-safe), BASEPRI-based critical sections that leave zero-latency interrupts untouched |
| Robustness | Stack painting with high-water marks, canary check on every context switch, argument validation, `k_panic` hook |
| Footprint | About 3.4 KB of flash and 1 KB of RAM (including the idle task's stack) for the whole kernel on Cortex-M3 at `-Os` |
| Ports | ARM Cortex-M3 (real hardware or QEMU), POSIX simulator built on `ucontext` |

## Architecture

The kernel is split along one sharp line: the **portable core** decides *which* task should run, and the **port** knows *how* to stop one task and resume another. The core never touches a CPU register; the port never makes a scheduling decision.

```mermaid
flowchart TB
    subgraph APP["Application"]
        T1["Task A"] --- T2["Task B"] --- ISR["Interrupt handlers"]
    end

    subgraph CORE["Portable kernel (kernel/)"]
        API["Public API<br/>k_task / k_sem / k_mutex / k_queue"]
        SCHED["Scheduler<br/>ready bitmap + 32 FIFO queues"]
        TIME["Time<br/>sorted delay list, k_tick()"]
        PI["Priority inheritance<br/>chain walk, deadlock check"]
        API --> SCHED
        API --> TIME
        API --> PI
        PI --> SCHED
        TIME --> SCHED
    end

    subgraph PORT["Port contract (include/kestrel/port.h)"]
        P1["port_irq_save / restore"]
        P2["port_yield (deferred switch)"]
        P3["port_task_init / port_start"]
    end

    subgraph M3["ports/cortex-m3"]
        PENDSV["PendSV handler (asm)<br/>saves r4-r11, swaps PSP"]
        SYSTICK["SysTick handler<br/>calls k_tick()"]
        BASEPRI["BASEPRI masking"]
    end

    subgraph SIM["ports/posix"]
        UCTX["swapcontext()"]
        VTIME["virtual time:<br/>advances only when idle"]
    end

    APP --> API
    SCHED --> PORT
    PORT --> M3
    PORT --> SIM
```

Every kernel object is built from a single data structure: an intrusive, circular, doubly-linked list (`include/kestrel/list.h`). A task carries two list nodes:

```mermaid
flowchart LR
    subgraph TCB["k_task_t"]
        SP["sp  (offset 0, read by asm)"]
        SN["sched_node"]
        EN["event_node"]
    end
    SN -- "when READY" --> RQ["ready[prio] FIFO"]
    SN -- "when sleeping with a timeout" --> DL["delay list<br/>(sorted by wake tick)"]
    EN -- "when waiting on an object" --> WQ["semaphore / mutex / queue<br/>wait queue (sorted by priority)"]
```

The two-node design is what makes "wait for a semaphore, but give up after 50 ms" cheap. The task sits on the semaphore's wait queue *and* on the delay list at the same time. Whichever event happens first (a `k_sem_give` or the 50th tick) unlinks the task from both lists in O(1), and records which one won in `wait_result`.

## How a context switch actually happens

This is the heart of any RTOS, and it is surprisingly short once each piece is understood. On Cortex-M, when an exception (interrupt) fires, the hardware itself pushes eight registers (`r0-r3, r12, lr, pc, xPSR`) onto the current stack. The kernel only has to save the other eight (`r4-r11`).

Kestrel runs tasks on the **process stack** (PSP) and handlers on the **main stack** (MSP). The context switch lives in the PendSV exception, configured with the lowest possible priority:

```mermaid
sequenceDiagram
    autonumber
    participant A as Task A (PSP)
    participant HW as Cortex-M3 hardware
    participant P as PendSV_Handler
    participant K as k_sched_switch()
    participant B as Task B (PSP)

    A->>HW: k_sem_give() wakes B, sets PENDSVSET
    Note over A: kernel lock released (BASEPRI = 0)
    HW->>HW: push r0-r3, r12, lr, pc, xPSR onto A's stack
    HW->>P: enter handler mode
    P->>P: stmdb r4-r11 onto A's stack, A.sp = PSP
    P->>K: pick highest ready task
    K-->>P: k_current = B
    P->>P: PSP = B.sp, ldmia r4-r11
    P->>HW: bx lr (EXC_RETURN 0xFFFFFFFD)
    HW->>HW: pop r0-r3, r12, lr, pc, xPSR from B's stack
    HW->>B: B resumes exactly where it stopped
```

The PendSV handler (`ports/cortex-m3/port_asm.S`) is about twenty instructions long. Three details are worth dwelling on, because they are the kind of thing interviewers like to probe:

1. **Why PendSV and not a direct switch?** A switch requested from an interrupt handler cannot happen immediately; the handler must finish first. Because PendSV has the lowest priority, it only runs once every other handler has returned, and it tail-chains straight after the last one with no extra stacking. In other words, "switch as soon as it is safe" comes for free from the NVIC.

2. **How does the first task start?** `port_task_init` builds a fake exception frame on each new stack, so a brand-new task looks exactly as if it had been switched out by PendSV a moment ago. The PC slot holds the task's entry point, `r0` holds its argument, and `lr` holds a trampoline that calls `k_task_exit()` if the function ever returns. `port_start` then issues an `SVC`, whose handler pops that frame. From the very first instruction, a task is entered through the same exception-return path as every later switch, so there is no special case to get wrong.

3. **Why does `sp` have to be the first field of `k_task_t`?** Because the assembly reads it as `ldr r0, [r1]`, with no offset. The header says so in a comment, and the test suite would fail immediately if someone reordered the struct.

### Deferred switching: the property that makes everything else simple

Every kernel function follows the same shape:

```c
uint32_t key = port_irq_save();      /* lock the kernel                     */
k_wake(waiter, K_OK);                /* manipulate lists                    */
k_resched();                         /* maybe call port_yield(): only pends */
port_irq_restore(key);               /* unlock: the switch happens HERE     */
```

`port_yield()` never switches on the spot. On Cortex-M it sets the PendSV pending bit, which cannot fire while BASEPRI masks it; on the simulator it sets a flag that `port_irq_restore` checks. As a result, kernel code can wake three tasks, change two priorities and *then* let the scheduler pick, without ever running on a half-updated data structure. Blocking uses the same trick: `k_block_current()` moves the caller off the ready list and pends a switch, and the caller sleeps *inside* its own `port_irq_restore()` call, waking up on the very next line to read `wait_result`.

## The scheduler

### O(1) selection

There are 32 ready queues, one per priority, and a 32-bit bitmap in which bit *p* is set whenever queue *p* is non-empty. Finding the most urgent task is:

```c
uint8_t prio = 31 - __builtin_clz(ready_bitmap);   /* compiles to one CLZ */
k_task_t *next = ready[prio].head.next->owner;
```

The idle task (priority 0) is always ready, so the bitmap is never zero. The cost is identical with 2 tasks or 200, which matters because a real-time system is judged by its *worst* case rather than its average.

### Time and timeouts

Tasks with a timeout sit on one delay list sorted by absolute wake-up tick. Each tick only inspects the head of the list, so a tick in which nothing expires costs a single comparison, however many tasks are sleeping.

Tick counters are 32-bit and wrap after about 49 days at 1 kHz. Kestrel compares ticks with signed differences, `(int32_t)(a - b) > 0`, so a deadline set just before the wrap still fires at the right moment just after it. Timeouts are clamped to 2^31 - 1 ticks to keep that comparison unambiguous.

`k_sleep_until` deserves a short example, because it is a classic interview question. Suppose a control loop must run every 10 ms and its work takes between 1 and 5 ms:

```c
/* WRONG: the period drifts by the length of the work, every iteration */
for (;;) { do_work(); k_sleep(10); }        /* runs at t = 0, 11, 24, 37, ... */

/* RIGHT: deadlines are computed from the previous deadline */
k_tick_t last = k_ticks();
for (;;) { k_sleep_until(&last, 10); do_work(); }   /* t = 10, 20, 30, 40, ... */
```

The `periodic_sleep_until` scenario checks exactly this, with deliberately varying "work", and also checks that an overrun returns `K_ELATE` instead of sleeping.

### Time slicing

When two or more tasks share the highest ready priority, the tick moves the running one to the back of its queue. A task that is *preempted* by a more urgent one, however, keeps its place at the front, so it does not lose the rest of its slice merely because something else interrupted it. The host scenario `tick_timeslice` and the QEMU scenario `timeslice_preemption` (two tasks spinning in `for (;;) counter++;` that both make progress) check this behaviour.

## Synchronisation primitives

### Direct hand-off

Both semaphores and queues hand the resource *directly* to the woken task. Consider a semaphore at zero with one waiter, W:

- **Naive design:** `give` increments the count to 1 and wakes W. Before W runs, a third task T calls `take`, sees 1, and takes it. W wakes up, finds 0, and must block again: it was woken for nothing, and its worst-case waiting time is now unbounded.
- **Kestrel:** `give` sees W waiting, leaves the count at 0, and marks W's wait as successful. When W runs, it already owns the unit, and T correctly finds nothing.

The `semaphore` scenario asserts `sem.count == 0` after three gives to three waiters for exactly this reason. Queues apply the same idea: a sender that finds a blocked receiver copies the item straight into the receiver's buffer, bypassing the ring entirely (one copy instead of two).

### Wait queues are ordered by priority

When several tasks wait for the same object, the most urgent is served first, and tasks of equal priority are served in arrival order, so none of them starves. The `semaphore` scenario creates waiters at priorities 2, 4 and 4, gives three times, and expects the trace `"abc"`: first the earlier priority-4 waiter, then the later one, and only then the priority-2 waiter.

### One API for tasks and interrupts

FreeRTOS has `xSemaphoreGive` and a separate `xSemaphoreGiveFromISR`. Kestrel has one `k_sem_give`, which is safe in both contexts, because its two building blocks are context-independent:

- `port_irq_save` uses `msr basepri_max`, which only ever *raises* the mask, so it nests correctly inside an interrupt that already runs with a mask;
- `port_yield` only pends PendSV, which is exactly what an ISR needs.

Blocking is the one thing an ISR can never do, so a blocking call from interrupt context is refused with `K_EPERM` rather than silently corrupting the system. The QEMU scenario `isr_gives_semaphore` raises a genuine NVIC interrupt three times and checks both the refusal and the resulting trace, `"iwmiwmiwm"` (ISR, then the woken task, then the interrupted task).

## Priority inheritance and the Pathfinder demo

### The bug

In July 1997, a few days after landing, the Mars Pathfinder lander began resetting itself. Three of its tasks shared an "information bus" protected by a lock:

| Task | Priority | Role |
|---|---|---|
| `bus_mgmt` | high | moves data on the bus; must complete within a deadline |
| `comms` | medium | long-running, never touches the bus |
| `meteo` | low | briefly takes the bus to publish weather data |

Occasionally, `meteo` took the lock, `bus_mgmt` woke up and blocked on it, and then `comms` preempted `meteo`. Now the highest-priority task was waiting for the lowest, which in turn was waiting for an unrelated medium task. That situation is **unbounded priority inversion**. A watchdog noticed that `bus_mgmt` had missed its deadline and reset the computer. Engineers diagnosed the problem from Earth and fixed it by turning on priority inheritance for that lock.

### The fix, in Kestrel

With inheritance, a task that holds a mutex temporarily runs at the priority of the most urgent task waiting for it. In the demo's phase 2, `meteo` is lifted to `bus_mgmt`'s priority the moment `bus_mgmt` blocks, so `comms` can no longer preempt it. `meteo` finishes its 6 ticks of work, releases the bus, drops back to low priority, and `bus_mgmt` gets the bus after 5 ticks instead of 55.

`examples/pathfinder/main.c` runs both phases on QEMU and builds the Gantt chart shown at the top of this page from `k_tick_hook`, which records which task owned the CPU at each tick. Its "work" is measured in **CPU time** (`run_ticks`), not wall-clock time, so a preempted task genuinely makes no progress, as it would on real hardware. CI runs the demo and fails unless phase 1 misses the deadline *and* phase 2 meets it.

### What makes inheritance hard to get right

Basic inheritance takes a few lines of code. Correct inheritance takes considerably more thought, and the scenarios each pin down one of the subtle cases:

| Case | What can go wrong | Kestrel's rule | Scenario |
|---|---|---|---|
| **Chains.** H waits on M2 owned by Mid, which waits on M1 owned by L | Only Mid is boosted, while L (the task that actually blocks everyone) stays low | The boost is propagated down the owner chain, bounded by `K_CFG_PI_MAX_DEPTH` | `mutex_inheritance_chain` |
| **Timeouts.** H stops waiting after 10 ticks | L keeps H's priority forever after, starving other tasks | A waiter that times out triggers a recomputation of its owner's priority | `mutex_timeout_drops_boost` |
| **Several mutexes.** L holds M1 (waiter at 5) and M2 (waiter at 7), then releases M2 | L drops to its base priority while the priority-5 task still waits on it | Priority is *recomputed* as `max(base, top waiter of each held mutex)` rather than "restored" | `mutex_inheritance_chain` |
| **Re-sorting.** A boosted task is itself blocked in a priority-ordered wait queue | It keeps its old position, so the queue is no longer ordered | `k_task_apply_prio` re-inserts it in every queue it is linked into | chain + timeout scenarios |
| **Cycles.** A holds M1 and wants M2, while B holds M2 and wants M1 | Both block forever | The owner chain is walked before blocking; a cycle returns `K_EDEADLK` | `mutex_deadlock_detection` |

The single function that enforces all of this is `k_task_deserved_prio()`: a task's effective priority is its base priority, raised to that of the most urgent waiter of every mutex it holds. Any event that could change the answer (a new waiter, a timeout, an unlock, or `k_task_set_priority`) simply recomputes it. There is no "saved priority to restore", which is the source of most inheritance bugs.

## Testing strategy

Testing a kernel is awkward. On real hardware, timing depends on interrupt jitter, so a test that asserts "task B runs before task C" may pass ten thousand times and then fail once. Kestrel's answer is to run **the same scenarios on two very different ports**:

```mermaid
flowchart LR
    SC["tests/scenarios/core.c<br/>13 portable scenarios"] --> HOST
    SC --> QEMU
    HS["tests/host/<br/>simulator-only scenarios<br/>+ list unit tests"] --> HOST
    TS["tests/target/<br/>hardware-only scenarios"] --> QEMU
    HOST["POSIX simulator<br/>deterministic, UBSan<br/>gcc + clang"]
    QEMU["Cortex-M3 in QEMU<br/>real PendSV, SysTick, NVIC<br/>one firmware image per scenario"]
```

**The simulator** (`ports/posix`) gives every task its own `ucontext` and stack, and implements `port_yield` with the same deferral rule as PendSV. Time is virtual: it advances only when the idle task runs, that is, when every other task is blocked. A scenario that sleeps for 30 ticks therefore finishes in microseconds, and it observes `k_ticks() == 30` exactly, every time. When nothing is waiting on a timeout and nothing is ready, the simulator reports `K_SIM_IDLE`, which acts as a free system-wide deadlock detector (`deadlock_is_reported`).

**QEMU** runs the identical scenario code against the real Cortex-M3 port: real exception entry, real PendSV, real SysTick preemption. Each scenario becomes a separate firmware image, because on hardware `k_start()` never returns; the image reports its verdict through ARM semihosting, so QEMU's exit status *is* the test result. A few scenarios only make sense on hardware: two tasks that spin forever without yielding, a spinning low-priority task that must be preempted on time by the SysTick, a genuine NVIC interrupt, and stack-overflow detection.

Tests describe behaviour as **traces**. Each task appends a letter, and the test compares the result with the expected sequence. The scenario reads almost like a timing diagram:

```c
static void pi_low(void *a)
{
    k_mutex_lock(&m1, K_FOREVER);
    SPAWN(1, "high", pi_high, NULL, 5); /* runs, blocks on m1               */
    KT_EQ(T(0)->prio, 5);               /* we inherited its priority        */
    SPAWN(2, "mid", pi_mid, NULL, 3);   /* cannot preempt us now            */
    kt_mark('L');
    k_mutex_unlock(&m1);                /* high runs, then mid              */
    kt_mark('l');
    KT_TRACE("hLHml");
}
```

To show that the tests can actually catch bugs, here is what happens if the single line that applies inheritance in `k_mutex_lock` is deleted:

```
    FAIL tests/scenarios/core.c:187: T(0)->prio == 5 (1 vs 5)
    FAIL tests/scenarios/core.c:194: trace "hmLHl" expected "hLHml"
[FAIL] mutex_priority_inheritance
```

The trace `"hmLHl"` is priority inversion caught in the act: `mid` ran while `high` was waiting.

CI (`.github/workflows/ci.yml`) runs the host suite with gcc and clang under UndefinedBehaviorSanitizer, the full QEMU suite, the Pathfinder demo, `cppcheck`, and publishes the kernel footprint in the job summary.

## Design decisions and trade-offs

**Static allocation only.** The kernel never calls `malloc`. Objects are declared by the application, so memory exhaustion is a link-time error rather than a run-time surprise, which is the norm in safety-oriented coding standards such as MISRA C. The cost is that tasks cannot be created from a variable-size pool at run time; for a microcontroller, that is rarely a real limitation.

**BASEPRI instead of disabling all interrupts.** `cpsid i` would be simpler, but it delays *every* interrupt while the kernel runs. With BASEPRI set to `0x40`, interrupts at priorities `0x00` and `0x20` (for example, a motor-control PWM fault) are never delayed by the RTOS. The rule that comes with it is strict and documented: such zero-latency handlers must never call the kernel.

**Direct hand-off in every primitive.** This was explained above; its deeper benefit is that no blocking path contains a retry loop, which keeps worst-case execution time analysable.

**Recompute priorities, never restore them.** Kestrel stores no "previous priority" to restore on unlock. It recomputes the deserved priority from first principles each time. This is slightly more work per unlock (a walk over the mutexes the task holds, usually one or two) and dramatically harder to get wrong.

**A bounded inheritance walk.** Chains are followed for at most `K_CFG_PI_MAX_DEPTH` (8) hops. Unbounded chains would make a mutex operation's cost depend on the whole system's lock graph; a system with chains longer than eight has a design problem that no kernel can fix.

**Separate ports with a narrow contract.** The port interface has seven functions. That narrowness is what makes the deterministic simulator possible, and it is also what would make an M4F (with lazy FPU stacking) or a RISC-V port a contained piece of work.

**One API for tasks and ISRs.** This is safer for users, since there is no wrong variant to call. It costs one `mrs ipsr` instruction on blocking calls, which is negligible.

**Task deletion is self-only.** A task can end itself (`k_task_exit`, or simply returning), but cannot kill another. Killing a task from outside, possibly while it holds a mutex or is midway through updating shared data, is a well-known source of subtle bugs; Kestrel avoids the problem rather than half-solving it. A finished task's TCB can be reused for a new task.

## Comparison with FreeRTOS

Kestrel is inspired by [FreeRTOS](https://www.freertos.org/), the most widely deployed open-source RTOS, and by the design notes of [Zephyr](https://zephyrproject.org/). It is an independent, from-scratch implementation for learning purposes, and it is not affiliated with either project or derived from their source code.

| Aspect | FreeRTOS | Kestrel |
|---|---|---|
| Scope | Mature, production-grade, dozens of ports, timers, event groups, stream buffers, TCP, MPU support | Teaching-sized kernel: tasks, semaphores, mutexes, queues; one hardware port |
| Allocation | Dynamic (several heap schemes) or static | Static only |
| Priority order | Higher number = more urgent | Same |
| Ready-task selection | Generic C loop, or optimised `CLZ` mode on ports that support it | Always bitmap + `CLZ`, O(1) |
| Critical sections | BASEPRI masking on Cortex-M3/M4 (`configMAX_SYSCALL_INTERRUPT_PRIORITY`) | Same idea, using `basepri_max` so that save/restore nests from any context |
| ISR API | Separate `...FromISR()` functions with an explicit "higher priority task woken" flag | Same functions everywhere; non-blocking calls are ISR-safe, blocking calls from an ISR return `K_EPERM` |
| Mutex priority inheritance | Yes; a holder's priority is returned to base when it releases its *last* held mutex | Recomputed on every relevant event, so it drops exactly as far as is safe after *each* unlock, propagates transitively, and is withdrawn when a waiter times out |
| Deadlock detection | No | Detects owner cycles on lock and returns `K_EDEADLK` |
| Semaphore / queue wake-up | Woken task re-checks the object and may need to retry | Direct hand-off: a woken task has always completed its operation |
| Host testing | POSIX/Windows simulator ports run real threads | Deterministic single-threaded simulator with virtual time, so exact traces can be asserted |
| Kernel size (Cortex-M3) | Typically 6 to 12 KB of ROM according to its FAQ, depending on configuration | About 3.4 KB, with far fewer features |

The honest summary is that FreeRTOS is a product and Kestrel is a study. Kestrel's goal was never to compete with it; the goal was to rebuild its central ideas well enough to explain every design choice, and in a few places (inheritance bookkeeping, deadlock detection, testability) to explore a different trade-off.

## API reference

All functions return `K_OK` (0) or a negative error code: `K_ETIMEOUT`, `K_EAGAIN`, `K_EPERM`, `K_EINVAL`, `K_EDEADLK`, `K_EOVERFLOW`, `K_ELATE`.

```c
/* kernel */
void      k_init(void);
void      k_start(void);
k_tick_t  k_ticks(void);
uint32_t  k_context_switches(void);

/* tasks: priorities 1..31, larger is more urgent */
int       k_task_create(k_task_t *t, const char *name, void (*entry)(void *), void *arg,
                        uint8_t prio, void *stack, size_t stack_bytes);
k_task_t *k_task_self(void);
void      k_yield(void);
void      k_sleep(k_tick_t ticks);
int       k_sleep_until(k_tick_t *last, k_tick_t period);
void      k_task_exit(void);
void      k_task_set_priority(k_task_t *t, uint8_t prio);
size_t    k_task_stack_unused(const k_task_t *t);
k_task_t *k_task_next(k_task_t *prev);          /* iterate, e.g. for a "top" view */

/* semaphores */
int k_sem_init(k_sem_t *s, uint32_t initial, uint32_t max);
int k_sem_take(k_sem_t *s, k_tick_t timeout);   /* ISR-safe with K_NO_WAIT */
int k_sem_give(k_sem_t *s);                     /* ISR-safe */

/* mutexes: recursive, priority inheritance, not usable from ISRs */
int k_mutex_init(k_mutex_t *m);
int k_mutex_lock(k_mutex_t *m, k_tick_t timeout);
int k_mutex_unlock(k_mutex_t *m);

/* queues */
int    k_queue_init(k_queue_t *q, void *buffer, size_t item_size, size_t capacity);
int    k_queue_send(k_queue_t *q, const void *item, k_tick_t timeout);  /* ISR-safe with K_NO_WAIT */
int    k_queue_recv(k_queue_t *q, void *item, k_tick_t timeout);        /* ISR-safe with K_NO_WAIT */
size_t k_queue_count(const k_queue_t *q);

/* weak hooks the application may override */
void k_idle_hook(void);
void k_tick_hook(void);
void k_stack_overflow_hook(k_task_t *t);
void k_panic(const char *why);
```

Configuration lives in `include/kestrel/config.h` (`K_CFG_TICK_HZ`, `K_CFG_TIMESLICE`, `K_CFG_PI_MAX_DEPTH`, `K_CFG_IDLE_STACK_BYTES`, `K_CFG_STACK_CHECK`); each option can be overridden with `-D` or a `kestrel_config.h`.

## Repository layout

```
include/kestrel/   public API, configuration, intrusive list, port contract
kernel/            portable core: scheduler and time, semaphores, mutexes, queues
ports/cortex-m3/   PendSV/SVC assembly, SysTick, BASEPRI critical sections
ports/posix/       deterministic ucontext simulator used by the host tests
bsp/lm3s6965/      startup code, vector table, linker script, UART, semihosting
lib/               a tiny printf, so firmware images do not need newlib
tests/             ktest harness, portable, host-only and target-only scenarios
examples/          the Mars Pathfinder priority-inversion demo
scripts/           QEMU runners
```

## Limitations and future work

- **One hardware port.** Cortex-M4F would add lazy FPU context stacking (an extra `EXC_RETURN` check in PendSV); RISC-V would replace PendSV with a software interrupt.
- **No tickless idle.** The tick fires every millisecond even when every task sleeps for seconds. Programming the timer for the next deadline from the delay list's head is the natural next step for low-power devices.
- **No software timers or event groups**, both of which could be built on the existing primitives.
- **No MPU isolation.** All tasks share one address space, as in most small RTOS configurations.
- **Fixed CPU clock assumption in the BSP.** The board file assumes QEMU's 12 MHz; real silicon would configure the PLL first.

## References

1. G. Reeves, "What really happened on Mars?", the Pathfinder flight-software team's own account, 1997. Republished by M. Jones, Microsoft Research.
2. L. Sha, R. Rajkumar, J. P. Lehoczky, "Priority Inheritance Protocols: An Approach to Real-Time Synchronization", *IEEE Transactions on Computers*, 39(9), 1990.
3. J. Yiu, *The Definitive Guide to ARM Cortex-M3 and Cortex-M4 Processors*, 3rd ed., Newnes, 2014 (chapters on exceptions, PendSV and OS support).
4. ARM, *ARMv7-M Architecture Reference Manual* (exception entry and return, BASEPRI).
5. R. Barry, *Mastering the FreeRTOS Real Time Kernel*, Real Time Engineers Ltd.

## License

MIT. See [LICENSE](LICENSE).

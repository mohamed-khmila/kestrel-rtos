/*
 * Kestrel RTOS - compile-time configuration.
 *
 * Every option can be overridden from the command line (-DK_CFG_...=...)
 * or by providing a "kestrel_config.h" on the include path and building
 * with -DK_HAVE_USER_CONFIG.
 */
#ifndef KESTREL_CONFIG_H
#define KESTREL_CONFIG_H

#ifdef K_HAVE_USER_CONFIG
#include "kestrel_config.h"
#endif

/* System tick frequency in Hz. 1 kHz gives 1 ms resolution. */
#ifndef K_CFG_TICK_HZ
#define K_CFG_TICK_HZ 1000u
#endif

/* Round-robin time slicing between tasks of equal priority. */
#ifndef K_CFG_TIMESLICE
#define K_CFG_TIMESLICE 1
#endif

/*
 * Maximum length of a priority-inheritance chain that the kernel will
 * walk (T1 waits on M1 owned by T2, which waits on M2 owned by T3 ...).
 * Bounding the walk keeps mutex operations deterministic.
 */
#ifndef K_CFG_PI_MAX_DEPTH
#define K_CFG_PI_MAX_DEPTH 8
#endif

/* Stack size of the idle task, in bytes. */
#ifndef K_CFG_IDLE_STACK_BYTES
#define K_CFG_IDLE_STACK_BYTES 512u
#endif

/* Check the stack canary of the outgoing task on every context switch. */
#ifndef K_CFG_STACK_CHECK
#define K_CFG_STACK_CHECK 1
#endif

#endif /* KESTREL_CONFIG_H */

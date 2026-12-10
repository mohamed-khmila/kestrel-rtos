/* X-macro list of the portable scenarios in core.c. */
#define KTEST_PORTABLE(X)              \
    X(preempt_on_create)               \
    X(sleep_wakeup_order)              \
    X(semaphore)                       \
    X(queue)                           \
    X(mutex_priority_inheritance)      \
    X(mutex_inheritance_chain)         \
    X(mutex_timeout_drops_boost)       \
    X(mutex_recursion_and_ownership)   \
    X(mutex_deadlock_detection)        \
    X(periodic_sleep_until)            \
    X(set_priority)                    \
    X(yield_round_robin)               \
    X(task_reuse)

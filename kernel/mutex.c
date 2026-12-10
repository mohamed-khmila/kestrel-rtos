/*
 * Kestrel RTOS - recursive mutexes with transitive priority inheritance.
 *
 * Priority inversion, the bug that reset the Mars Pathfinder lander in
 * 1997, looks like this:
 *
 *     High   ----------[lock M: blocks]..................[runs]
 *     Medium ---------------------[runs, runs, runs, runs]
 *     Low    [lock M]--[preempted.......................][unlock M]
 *
 * High waits for Low, but Low cannot run because Medium (which does not
 * even use M) is more urgent than Low. High is effectively blocked by
 * Medium for an unbounded time.
 *
 * Inheritance fixes this by lending High's priority to Low for as long as
 * Low holds M:
 *
 *     High   ----------[lock M: blocks][runs]
 *     Low    [lock M]--[runs at High's prio][unlock M -> back to Low]
 *     Medium --------------------------------------[runs]
 *
 * Rules implemented here
 *   1. A task's effective priority = max(base priority, the most urgent
 *      waiter of every mutex it holds)  -> k_task_deserved_prio().
 *   2. The rule is applied transitively: if Low is itself waiting on a
 *      second mutex, the boost travels on to that mutex's owner
 *      -> k_task_apply_prio() walks the chain.
 *   3. Every event that can change rule 1 recomputes it: a new waiter,
 *      a waiter timing out, an unlock, or a base priority change.
 *   4. Unlocking hands ownership directly to the most urgent waiter.
 *   5. A lock that would close a cycle of owners returns K_EDEADLK
 *      instead of hanging forever.
 */
#include "internal.h"

int k_mutex_init(k_mutex_t *m)
{
    if (m == NULL) {
        return K_EINVAL;
    }
    m->owner = NULL;
    m->lock_count = 0;
    k_list_init(&m->waiters);
    k_node_init(&m->held_node, m);
    return K_OK;
}

static void take_ownership(k_mutex_t *m, k_task_t *t)
{
    m->owner = t;
    m->lock_count = 1;
    k_list_push_back(&t->held_mutexes, &m->held_node);
}

/* Would `t` waiting on `m` close a cycle t -> m -> owner -> ... -> t ? */
static bool would_deadlock(const k_mutex_t *m, const k_task_t *t)
{
    const k_task_t *o = m->owner;
    for (unsigned i = 0; o != NULL && i < 4u * K_CFG_PI_MAX_DEPTH; i++) {
        if (o == t) {
            return true;
        }
        o = o->blocked_on != NULL ? o->blocked_on->owner : NULL;
    }
    return false;
}

int k_mutex_lock(k_mutex_t *m, k_tick_t timeout)
{
    if (m == NULL) {
        return K_EINVAL;
    }
    if (port_in_isr()) {
        return K_EPERM; /* ownership is meaningless in interrupt context */
    }

    uint32_t key = port_irq_save();
    k_task_t *self = k_current;

    if (m->owner == NULL) {
        take_ownership(m, self);
        port_irq_restore(key);
        return K_OK;
    }
    if (m->owner == self) {
        m->lock_count++;
        port_irq_restore(key);
        return K_OK;
    }
    if (timeout == K_NO_WAIT) {
        port_irq_restore(key);
        return K_EAGAIN;
    }
    if (would_deadlock(m, self)) {
        port_irq_restore(key);
        return K_EDEADLK;
    }

    self->blocked_on = m;
    k_block_current(&m->waiters, timeout);

    /* Rule 2: lend our priority to the owner (and down the chain). */
    k_task_t *owner = m->owner;
    k_task_apply_prio(owner, k_task_deserved_prio(owner));

    port_irq_restore(key); /* <- we sleep here */

    /* Woken either by unlock (K_OK, we are the owner now) or by timeout
     * (K_ETIMEOUT, and k_tick already undid the boost we gave). */
    return k_current->wait_result;
}

int k_mutex_unlock(k_mutex_t *m)
{
    if (m == NULL) {
        return K_EINVAL;
    }
    if (port_in_isr()) {
        return K_EPERM;
    }

    uint32_t key = port_irq_save();
    k_task_t *self = k_current;

    if (m->owner != self) {
        port_irq_restore(key);
        return K_EPERM;
    }
    if (--m->lock_count > 0) {
        port_irq_restore(key);
        return K_OK;
    }

    k_list_remove(&m->held_node);
    k_task_t *next = k_waitq_first(&m->waiters);
    if (next != NULL) {
        /* Rule 4: direct hand-off to the most urgent waiter. */
        next->blocked_on = NULL;
        k_wake(next, K_OK);
        take_ownership(m, next);
        /* Remaining waiters of m now boost the new owner. */
        k_task_apply_prio(next, k_task_deserved_prio(next));
    } else {
        m->owner = NULL;
    }

    /* Rule 3: give back whatever we borrowed through m. */
    k_task_apply_prio(self, k_task_deserved_prio(self));
    k_resched();
    port_irq_restore(key);
    return K_OK;
}

void k_mutex_waiter_gone(k_mutex_t *m)
{
    k_task_t *owner = m->owner;
    if (owner != NULL) {
        k_task_apply_prio(owner, k_task_deserved_prio(owner));
    }
}

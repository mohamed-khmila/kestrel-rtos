/*
 * Kestrel RTOS - counting semaphores.
 *
 * Direct hand-off: when k_sem_give finds a waiter, the unit is passed
 * straight to that task instead of incrementing the count. Without this,
 * a third task could slip in between "count++" and the woken task running
 * and steal the unit, so the waiter would wake up empty-handed and have to
 * retry. Hand-off makes a successful wake-up a guarantee, which keeps the
 * blocking path free of retry loops and keeps worst-case timing bounded.
 */
#include "internal.h"

int k_sem_init(k_sem_t *s, uint32_t initial, uint32_t max)
{
    if (s == NULL || max == 0 || initial > max) {
        return K_EINVAL;
    }
    s->count = initial;
    s->max = max;
    k_list_init(&s->waiters);
    return K_OK;
}

int k_sem_take(k_sem_t *s, k_tick_t timeout)
{
    if (s == NULL) {
        return K_EINVAL;
    }
    if (timeout != K_NO_WAIT && port_in_isr()) {
        return K_EPERM; /* an interrupt handler can never block */
    }

    uint32_t key = port_irq_save();
    if (s->count > 0) {
        s->count--;
        port_irq_restore(key);
        return K_OK;
    }
    if (timeout == K_NO_WAIT) {
        port_irq_restore(key);
        return K_EAGAIN;
    }
    k_block_current(&s->waiters, timeout);
    port_irq_restore(key); /* <- the context switch happens here */

    /* We run again: either k_sem_give handed us the unit (K_OK) or the
     * timeout expired (K_ETIMEOUT, preset by k_block_current). */
    return k_current->wait_result;
}

int k_sem_give(k_sem_t *s)
{
    if (s == NULL) {
        return K_EINVAL;
    }
    int rc = K_OK;
    uint32_t key = port_irq_save();
    k_task_t *w = k_waitq_first(&s->waiters);
    if (w != NULL) {
        k_wake(w, K_OK);
        k_resched();
    } else if (s->count < s->max) {
        s->count++;
    } else {
        rc = K_EOVERFLOW;
    }
    port_irq_restore(key);
    return rc;
}

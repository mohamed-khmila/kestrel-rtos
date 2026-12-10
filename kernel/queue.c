/*
 * Kestrel RTOS - fixed-size message queues with copy semantics.
 *
 * The queue is a ring buffer of `capacity` items of `item_size` bytes.
 * Items are copied in and out, so a sender may reuse its buffer as soon
 * as k_queue_send returns, which is the property that makes queues the
 * safe default for passing data between tasks and from ISRs to tasks.
 *
 * Like semaphores, queues use direct hand-off when someone is waiting:
 *   - send with a blocked receiver copies straight into the receiver's
 *     buffer (the ring is bypassed; one copy instead of two);
 *   - recv from a full queue with a blocked sender takes the head item
 *     and immediately moves the sender's item into the freed slot.
 * A woken task has therefore always completed its operation.
 */
#include "internal.h"

int k_queue_init(k_queue_t *q, void *buffer, size_t item_size, size_t capacity)
{
    if (q == NULL || buffer == NULL || item_size == 0 || capacity == 0) {
        return K_EINVAL;
    }
    q->buf = buffer;
    q->item_size = item_size;
    q->capacity = capacity;
    q->count = 0;
    q->head = 0;
    q->tail = 0;
    k_list_init(&q->senders);
    k_list_init(&q->receivers);
    return K_OK;
}

static void ring_put(k_queue_t *q, const void *item)
{
    k_memcpy(q->buf + q->tail * q->item_size, item, q->item_size);
    q->tail = (q->tail + 1u) % q->capacity;
    q->count++;
}

static void ring_get(k_queue_t *q, void *item)
{
    k_memcpy(item, q->buf + q->head * q->item_size, q->item_size);
    q->head = (q->head + 1u) % q->capacity;
    q->count--;
}

int k_queue_send(k_queue_t *q, const void *item, k_tick_t timeout)
{
    if (q == NULL || item == NULL) {
        return K_EINVAL;
    }
    if (timeout != K_NO_WAIT && port_in_isr()) {
        return K_EPERM;
    }

    uint32_t key = port_irq_save();
    k_task_t *r = k_waitq_first(&q->receivers);
    if (r != NULL) {
        /* A receiver is blocked, so the ring is empty: hand off directly. */
        k_memcpy(r->wait_data, item, q->item_size);
        k_wake(r, K_OK);
        k_resched();
        port_irq_restore(key);
        return K_OK;
    }
    if (q->count < q->capacity) {
        ring_put(q, item);
        port_irq_restore(key);
        return K_OK;
    }
    if (timeout == K_NO_WAIT) {
        port_irq_restore(key);
        return K_EAGAIN;
    }
    k_current->wait_data = (void *)(uintptr_t)item;
    k_block_current(&q->senders, timeout);
    port_irq_restore(key);
    return k_current->wait_result;
}

int k_queue_recv(k_queue_t *q, void *item, k_tick_t timeout)
{
    if (q == NULL || item == NULL) {
        return K_EINVAL;
    }
    if (timeout != K_NO_WAIT && port_in_isr()) {
        return K_EPERM;
    }

    uint32_t key = port_irq_save();
    if (q->count > 0) {
        ring_get(q, item);
        k_task_t *s = k_waitq_first(&q->senders);
        if (s != NULL) {
            /* The queue was full and a sender waits: refill the slot. */
            ring_put(q, s->wait_data);
            k_wake(s, K_OK);
            k_resched();
        }
        port_irq_restore(key);
        return K_OK;
    }
    if (timeout == K_NO_WAIT) {
        port_irq_restore(key);
        return K_EAGAIN;
    }
    k_current->wait_data = item;
    k_block_current(&q->receivers, timeout);
    port_irq_restore(key);
    return k_current->wait_result;
}

size_t k_queue_count(const k_queue_t *q)
{
    return q->count;
}

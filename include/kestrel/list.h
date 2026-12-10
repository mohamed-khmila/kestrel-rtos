/*
 * Kestrel RTOS - intrusive circular doubly-linked list.
 *
 * Every kernel container (ready queues, the delay list, wait queues of
 * semaphores, mutexes and queues) is built from this one structure. The
 * nodes live inside the objects being linked, so no memory is ever
 * allocated to put a task on a list: insertion and removal are a handful
 * of pointer writes and cannot fail.
 */
#ifndef KESTREL_LIST_H
#define KESTREL_LIST_H

#include <stdbool.h>
#include <stddef.h>

typedef struct k_node {
    struct k_node *next;
    struct k_node *prev;
    void *owner; /* object that contains this node (usually a k_task_t) */
} k_node_t;

typedef struct k_list {
    k_node_t head; /* sentinel: head.next is the first element */
} k_list_t;

static inline void k_list_init(k_list_t *l)
{
    l->head.next = &l->head;
    l->head.prev = &l->head;
    l->head.owner = NULL;
}

static inline void k_node_init(k_node_t *n, void *owner)
{
    n->next = NULL;
    n->prev = NULL;
    n->owner = owner;
}

static inline bool k_list_empty(const k_list_t *l)
{
    return l->head.next == &l->head;
}

/* True when the list holds two or more elements. */
static inline bool k_list_has_many(const k_list_t *l)
{
    return !k_list_empty(l) && l->head.next->next != &l->head;
}

static inline bool k_node_linked(const k_node_t *n)
{
    return n->next != NULL;
}

static inline k_node_t *k_list_first(const k_list_t *l)
{
    return k_list_empty(l) ? NULL : l->head.next;
}

/* Insert n immediately before pos. */
static inline void k_list_insert_before(k_node_t *pos, k_node_t *n)
{
    n->next = pos;
    n->prev = pos->prev;
    pos->prev->next = n;
    pos->prev = n;
}

static inline void k_list_push_back(k_list_t *l, k_node_t *n)
{
    k_list_insert_before(&l->head, n);
}

static inline void k_list_push_front(k_list_t *l, k_node_t *n)
{
    k_list_insert_before(l->head.next, n);
}

static inline void k_list_remove(k_node_t *n)
{
    n->prev->next = n->next;
    n->next->prev = n->prev;
    n->next = NULL;
    n->prev = NULL;
}

static inline size_t k_list_count(const k_list_t *l)
{
    size_t c = 0;
    for (const k_node_t *n = l->head.next; n != &l->head; n = n->next) {
        c++;
    }
    return c;
}

#define K_LIST_FOREACH(list, it) \
    for (k_node_t *it = (list)->head.next; it != &(list)->head; it = it->next)

#endif /* KESTREL_LIST_H */

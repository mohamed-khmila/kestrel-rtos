/* Plain unit tests of the intrusive list, independent of the scheduler. */
#include "ktest.h"

int test_list(void)
{
    int before = ktest_failures();
    k_list_t l;
    k_node_t a, b, c;
    k_list_init(&l);
    k_node_init(&a, (void *)1);
    k_node_init(&b, (void *)2);
    k_node_init(&c, (void *)3);

    KT_CHECK(k_list_empty(&l));
    KT_CHECK(!k_list_has_many(&l));
    KT_CHECK(k_list_first(&l) == NULL);

    k_list_push_back(&l, &a);
    KT_CHECK(!k_list_has_many(&l));
    k_list_push_back(&l, &c);
    k_list_insert_before(&c, &b);
    KT_EQ(k_list_count(&l), 3);
    KT_CHECK(k_list_has_many(&l));

    long order = 0;
    K_LIST_FOREACH (&l, it) {
        order = order * 10 + (long)(uintptr_t)it->owner;
    }
    KT_EQ(order, 123);

    k_list_remove(&b);
    KT_CHECK(!k_node_linked(&b));
    KT_EQ(k_list_count(&l), 2);
    k_list_push_front(&l, &b);
    KT_CHECK(k_list_first(&l) == &b);
    k_list_remove(&a);
    k_list_remove(&b);
    k_list_remove(&c);
    KT_CHECK(k_list_empty(&l));
    return ktest_failures() - before;
}

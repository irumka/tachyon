#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>

#define CAP 4
#define MASK (CAP - 1)

struct Slot {
    atomic_uint seq;
    int val;
};

static struct Slot slots[CAP];
static atomic_uint enqPos = 0;
static atomic_uint deqPos = 0;
static atomic_int popSum = 0;

static void pushVal(int v) {
    unsigned pos = atomic_load_explicit(&enqPos, memory_order_relaxed);
    for (;;) {
        struct Slot* s = &slots[pos & MASK];
        unsigned seq = atomic_load_explicit(&s->seq, memory_order_acquire);
        intptr_t diff = (intptr_t)seq - (intptr_t)pos;
        if (diff == 0) {
            if (atomic_compare_exchange_weak_explicit(&enqPos, &pos, pos + 1, memory_order_relaxed, memory_order_relaxed)) {
                s->val = v;
                atomic_store_explicit(&s->seq, pos + 1, memory_order_release);
                return;
            }
        } else {
            pos = atomic_load_explicit(&enqPos, memory_order_relaxed);
        }
    }
}

static int popVal(void) {
    unsigned pos = atomic_load_explicit(&deqPos, memory_order_relaxed);
    for (;;) {
        struct Slot* s = &slots[pos & MASK];
        unsigned seq = atomic_load_explicit(&s->seq, memory_order_acquire);
        intptr_t diff = (intptr_t)seq - (intptr_t)(pos + 1);
        if (diff == 0) {
            if (atomic_compare_exchange_weak_explicit(&deqPos, &pos, pos + 1, memory_order_relaxed, memory_order_relaxed)) {
                int v = s->val;
                atomic_store_explicit(&s->seq, pos + CAP, memory_order_release);
                return v;
            }
        } else {
            pos = atomic_load_explicit(&deqPos, memory_order_relaxed);
        }
    }
}

static void* p1(void* arg) {
    (void)arg;
    pushVal(10);
    return NULL;
}

static void* p2(void* arg) {
    (void)arg;
    pushVal(20);
    return NULL;
}

static void* c1(void* arg) {
    (void)arg;
    int v = popVal();
    atomic_fetch_add_explicit(&popSum, v, memory_order_relaxed);
    return NULL;
}

static void* c2(void* arg) {
    (void)arg;
    int v = popVal();
    atomic_fetch_add_explicit(&popSum, v, memory_order_relaxed);
    return NULL;
}

int main(void) {
    for (unsigned i = 0; i < CAP; ++i) {
        atomic_init(&slots[i].seq, i);
        slots[i].val = 0;
    }
    pthread_t t1, t2, t3, t4;
    pthread_create(&t1, NULL, p1, NULL);
    pthread_create(&t2, NULL, p2, NULL);
    pthread_create(&t3, NULL, c1, NULL);
    pthread_create(&t4, NULL, c2, NULL);
    pthread_join(t1, NULL);
    pthread_join(t2, NULL);
    pthread_join(t3, NULL);
    pthread_join(t4, NULL);
    assert(atomic_load_explicit(&popSum, memory_order_relaxed) == 30);
    return 0;
}

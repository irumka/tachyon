#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>

#define CAP 4
#define MASK (CAP - 1)
#define COUNT 3

static int buf[CAP];
static atomic_uint head = 0;
static atomic_uint tail = 0;

static void* producer(void* arg) {
    (void)arg;
    for (int i = 1; i <= COUNT; ++i) {
        unsigned t = atomic_load_explicit(&tail, memory_order_relaxed);
        while (t - atomic_load_explicit(&head, memory_order_acquire) >= CAP) {
        }
        buf[t & MASK] = i;
        atomic_store_explicit(&tail, t + 1, memory_order_release);
    }
    return NULL;
}

static void* consumer(void* arg) {
    (void)arg;
    for (int i = 1; i <= COUNT; ++i) {
        unsigned h = atomic_load_explicit(&head, memory_order_relaxed);
        while (atomic_load_explicit(&tail, memory_order_acquire) == h) {
        }
        int v = buf[h & MASK];
        assert(v == i);
        atomic_store_explicit(&head, h + 1, memory_order_release);
    }
    return NULL;
}

int main(void) {
    pthread_t p, c;
    pthread_create(&p, NULL, producer, NULL);
    pthread_create(&c, NULL, consumer, NULL);
    pthread_join(p, NULL);
    pthread_join(c, NULL);
    return 0;
}

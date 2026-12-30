#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>

static atomic_uint seq = 0;
static atomic_int dataA = 0;
static atomic_int dataB = 0;

static void* writer(void* arg) {
    (void)arg;
    for (int v = 1; v <= 2; ++v) {
        unsigned s = atomic_load_explicit(&seq, memory_order_relaxed);
        atomic_store_explicit(&seq, s + 1, memory_order_release);
        atomic_thread_fence(memory_order_release);
        atomic_store_explicit(&dataA, v, memory_order_relaxed);
        atomic_store_explicit(&dataB, v, memory_order_relaxed);
        atomic_store_explicit(&seq, s + 2, memory_order_release);
    }
    return NULL;
}

static void* reader(void* arg) {
    (void)arg;
    unsigned s0 = atomic_load_explicit(&seq, memory_order_acquire);
    if ((s0 & 1U) == 0U) {
        int a = atomic_load_explicit(&dataA, memory_order_relaxed);
        int b = atomic_load_explicit(&dataB, memory_order_relaxed);
        atomic_thread_fence(memory_order_acquire);
        unsigned s1 = atomic_load_explicit(&seq, memory_order_acquire);
        if (s0 == s1) {
            assert(a == b);
        }
    }
    return NULL;
}

int main(void) {
    pthread_t w, r;
    pthread_create(&w, NULL, writer, NULL);
    pthread_create(&r, NULL, reader, NULL);
    pthread_join(w, NULL);
    pthread_join(r, NULL);
    return 0;
}

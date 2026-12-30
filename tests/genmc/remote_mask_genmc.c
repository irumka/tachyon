#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>

struct Node {
    int val;
    int next;
};

static struct Node nodes[3];
static atomic_int remoteHead = -1;
static atomic_uint remotePendingMask = 0;
static atomic_int collected = 0;

static void remotePush(int idx) {
    int old = atomic_load_explicit(&remoteHead, memory_order_relaxed);
    for (;;) {
        nodes[idx].next = old;
        if (atomic_compare_exchange_weak_explicit(&remoteHead, &old, idx, memory_order_release, memory_order_relaxed)) {
            if (old == -1) {
                atomic_fetch_or_explicit(&remotePendingMask, 1U, memory_order_release);
            }
            return;
        }
    }
}

static void drainRemote(void) {
    int cur = atomic_exchange_explicit(&remoteHead, -1, memory_order_acquire);
    while (cur != -1) {
        assert(nodes[cur].val == cur + 1);
        atomic_fetch_add_explicit(&collected, 1, memory_order_relaxed);
        cur = nodes[cur].next;
    }
}

static void* remoteThread1(void* arg) {
    (void)arg;
    nodes[0].val = 1;
    remotePush(0);
    return NULL;
}

static void* remoteThread2(void* arg) {
    (void)arg;
    nodes[1].val = 2;
    remotePush(1);
    return NULL;
}

static void* ownerThread(void* arg) {
    (void)arg;
    if (atomic_exchange_explicit(&remotePendingMask, 0U, memory_order_acquire) != 0U) {
        drainRemote();
    }
    return NULL;
}

int main(void) {
    pthread_t r1, r2, o;
    pthread_create(&r1, NULL, remoteThread1, NULL);
    pthread_create(&r2, NULL, remoteThread2, NULL);
    pthread_create(&o, NULL, ownerThread, NULL);
    pthread_join(r1, NULL);
    pthread_join(r2, NULL);
    pthread_join(o, NULL);
    drainRemote();
    assert(atomic_load_explicit(&collected, memory_order_relaxed) == 2);
    return 0;
}

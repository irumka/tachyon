#include "tachyon/concurrent/AtomicUtils.hpp"

uint64_t availableCores() {
    cpu_set_t cpuset;
    CPU_ZERO(&cpuset);
    if (sched_getaffinity(0, sizeof(cpuset), &cpuset) == -1) {
        return 0;
    }
    return static_cast<uint64_t>(CPU_COUNT(&cpuset));
}

int currentCore() {
    return sched_getcpu();
}

bool pinThreadToCore(int core_id) {
    if (core_id < 0 || core_id >= CPU_SETSIZE) {
        return false;
    }
    cpu_set_t cpuset;
    CPU_ZERO(&cpuset);
    CPU_SET(static_cast<size_t>(core_id), &cpuset);
    if (sched_setaffinity(0, sizeof(cpuset), &cpuset) == -1) {
        return false;
    }
    return true;
}
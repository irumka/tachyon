# Tachyon Concurrent Benchmarks

Benchmarks from `./build/Linux/bench/tachyon_bench_concurrent`, `./build/Linux/bench/tachyon_bench_allocators` (`2026-12-30`), and `perf stat`.

## Test Machine & Setup

- **CPU**: 20 logical CPUs (hybrid P-cores + E-cores; L1d 48 KiB x10, L1i 32 KiB x10, L2 1280 KiB x10, L3 24 MiB)
- **TSC**: Calibrated `2.995 GHz` (`InvariantTSC() == true`)
- **Build**: `bench` preset (`-O3 -DNDEBUG -march=native`), GCC 16.2.1
- **Telemetry**: `HdrHistogram_c` `0.12.1` (`sig=3`), `nr_hugepages = 0` (4 MiB -> 2 MiB aligned fallback with `MAP_POPULATE` / THP)
- **Comparison targets**: `glibc_malloc` (`std::malloc`/`std::free` with `tcache`), `mimalloc` `v2.5.6` (`MI_OVERRIDE=OFF`), `MutexPool`, and `ThreadSavePool`

---

## 1. Timer & Lock-Free Queues (Open-Loop, `ns`)

From `./build/Linux/bench/tachyon_bench_concurrent` (`period = 500 ns` for queues, `2000 ns` for SPSC ping-pong).

| Benchmark                       | p50    | p99     | p99.9   | p99.99  | max     |
| ------------------------------- | ------ | ------- | ------- | ------- | ------- |
| `Timer (lfence+rdtsc/rdtscp)`   | 38     | 50      | 66      | 311     | 39,849  |
| `SPSC Ping-Pong (one-way)`      | 253    | 16,356  | 43,610  | 59,529  | 61,025  |
| `MPMCRingBuffer (1P1C)`         | 175    | 12,350  | 35,939  | 47,819  | 50,725  |
| `FAAQueue (1P1C)`               | 218    | 15,993  | 36,388  | 42,542  | 43,973  |
| `MSQueue (1P1C)`                | 6,874  | 161,964 | 203,759 | 217,434 | 221,708 |

- `MPMCRingBuffer` is the lowest-latency MPMC queue in this run (`175 ns` p50, `12.4 us` p99).
- `FAAQueue` stays close behind (`218 ns` p50, `16.0 us` p99).
- `MSQueue` suffers from per-push `new Node` allocation under open-loop pacing (`6.87 us` p50, `162 us` p99).
- Queue tail latency (`p99.9` at ~36–50 us) includes OS scheduling jitter on non-isolated cores.

---

## 2. Allocators: Local Fast-Path (LIFO vs FIFO Window)

From `./build/Linux/bench/tachyon_bench_allocators` (Section 1). Each operation reads the old block, frees it, allocates a new one, and touches payload bytes.

| Workload        | Allocator        | Throughput  | p99    | vs glibc |
| --------------- | ---------------- | ----------- | ------ | -------- |
| LIFO 1K x 64B   | `mimalloc`       | 19.50 M/s   | 44 ns  | 1.29x    |
| LIFO 1K x 64B   | `ThreadSavePool` | 18.49 M/s   | 46 ns  | 1.23x    |
| LIFO 1K x 64B   | `glibc_malloc`   | 15.06 M/s   | 60 ns  | 1.00x    |
| FIFO 1K x 64B   | `mimalloc`       | 20.18 M/s   | 40 ns  | 1.10x    |
| FIFO 1K x 64B   | `ThreadSavePool` | 19.91 M/s   | 39 ns  | 1.09x    |
| FIFO 1K x 64B   | `glibc_malloc`   | 18.29 M/s   | 44 ns  | 1.00x    |
| FIFO 64K x 64B  | `glibc_malloc`   | 20.72 M/s   | 32 ns  | 1.00x    |
| FIFO 64K x 64B  | `mimalloc`       | 19.97 M/s   | 40 ns  | 0.96x    |
| FIFO 64K x 64B  | `ThreadSavePool` | 17.57 M/s   | 54 ns  | 0.85x    |
| FIFO 64K x 512B | `mimalloc`       | 21.60 M/s   | 40 ns  | 1.16x    |
| FIFO 64K x 512B | `glibc_malloc`   | 18.62 M/s   | 41 ns  | 1.00x    |
| FIFO 64K x 512B | `ThreadSavePool` | 15.85 M/s   | 104 ns | 0.85x    |
| FIFO 1M x 64B   | `glibc_malloc`   | 19.03 M/s   | 40 ns  | 1.00x    |
| FIFO 1M x 64B   | `mimalloc`       | 16.63 M/s   | 54 ns  | 0.87x    |
| FIFO 1M x 64B   | `ThreadSavePool` | 13.63 M/s   | 68 ns  | 0.72x    |
| FIFO 64K x 4KB  | `ThreadSavePool` | 13.84 M/s   | 172 ns | 1.18x    |
| FIFO 64K x 4KB  | `mimalloc`       | 12.05 M/s   | 102 ns | 1.03x    |
| FIFO 64K x 4KB  | `glibc_malloc`   | 11.73 M/s   | 194 ns | 1.00x    |

- In L1/L2 (`1K x 64B`), `ThreadSavePool` matches `mimalloc` and beats `glibc_malloc` by 1.09x–1.23x.
- At `FIFO 64K x 4KB`, `ThreadSavePool` leads all three (`13.84 M/s`).
- For large single-threaded FIFO windows (`64K`/`1M` small blocks), `glibc_malloc` keeps tight single-arena locality and stays faster.

---

## 3. HFT LOB Mixed-Size Churn (`300K ops`, `ns`)

55% 32–64 B, 25% 128–256 B, 15% 512 B–4 KiB, 5% 16–64 KiB; ~90% short-lived, ~10% long-lived.

| Allocator        | p50 | p99 | vs glibc (p99) |
| ---------------- | --- | --- | -------------- |
| `mimalloc`       | 34  | 97  | 1.96x          |
| `ThreadSavePool` | 47  | 151 | 1.26x          |
| `glibc_malloc`   | 34  | 190 | 1.00x          |

- `ThreadSavePool` beats `glibc_malloc` at p99 (`151 ns` vs `190 ns`).
- `mimalloc` leads p99 (`97 ns`).

---

## 4. Cross-Thread Handoff (`Mops/s` and `alloc p99 / free p99`)

Producers allocate, touch payload, and push pointers through `MPMCRingBuffer`; consumers read payload and deallocate.

| Topology             | `glibc_malloc`        | `mimalloc`            | `ThreadSavePool`      | vs glibc (Mops/s) |
| -------------------- | --------------------- | --------------------- | --------------------- | ----------------- |
| `1P->1C d=16 64B`    | 8.16M (92 / 86 ns)    | 9.32M (178 / 64 ns)   | 9.16M (53 / 78 ns)    | 1.12x             |
| `1P->1C d=2048 64B`  | 8.41M (276 / 251 ns)  | 10.25M (102 / 64 ns)  | 8.97M (56 / 82 ns)    | 1.07x             |
| `4P->1C d=2048 64B`  | 2.24M (1476 / 2753 ns)| 3.70M (618 / 279 ns)  | 3.46M (213 / 307 ns)  | 1.54x             |
| `1P->4C d=2048 64B`  | 1.29M (4225 / 5993 ns)| 3.48M (492 / 359 ns)  | 3.41M (413 / 375 ns)  | 2.64x             |
| `4P->4C d=16 64B`    | 4.01M (4035 / 5370 ns)| 7.32M (2685 / 552 ns) | 7.32M (729 / 538 ns)  | 1.83x             |
| `4P->4C d=2048 64B`  | 4.23M (2833 / 6046 ns)| 7.72M (2388 / 510 ns) | 8.48M (659 / 496 ns)  | 2.00x             |
| `4P->4C d=2048 256B` | 4.44M (2737 / 5715 ns)| 8.01M (2153 / 483 ns) | 8.22M (712 / 500 ns)  | 1.85x             |
| `4P->4C d=2048 1500B`| 4.13M (4625 / 5429 ns)| 7.20M (783 / 521 ns)  | 8.34M (700 / 498 ns)  | 2.02x             |

- `ThreadSavePool` beats `glibc_malloc` in **8 out of 8** cross-thread topologies (1.07x to 2.64x throughput).
- Under symmetric `4P->4C d=2048` (`64B`, `256B`, `1500B`), `ThreadSavePool` beats both `glibc_malloc` and `mimalloc` (`8.22–8.48 Mops/s`).
- In `1P->4C`, `ThreadSavePool` cuts consumer `free` p99 by ~16x vs `glibc_malloc` (`375 ns` vs `5,993 ns`).
- On `4P->4C` in the open-loop `bench_concurrent` run, `MutexPool` collapsed to `31.3 ms` p50 (`61.4 ms` p99) while `ThreadSavePool` stayed at `137 ns` p50 (`35.6 us` p99).

---

## 5. Open-Loop Micro-Bursts (News Shock, `1P->1C 128B`)

Base rate `250K ops/s` with a `15x` burst for `3 ms` every `100 ms` (`actual_tsc - scheduled_tsc`, no `record_corrected`).

| Allocator        | p50    | p99     | vs glibc (p99) |
| ---------------- | ------ | ------- | -------------- |
| `ThreadSavePool` | 331 ns | 24.2 us | 193x           |
| `mimalloc`       | 361 ns | 118.8 us| 39.4x          |
| `glibc_malloc`   | 703 ns | 4.68 ms | 1.00x          |

- `glibc_malloc` stalls to `4.68 ms` at p99 when the burst overflows `tcache` and hits arena contention / kernel paths.
- `ThreadSavePool` stays flat at `24.2 us` p99 (fastest of all three in this run).

---

## 6. Medium / Huge Boundaries & Aligned (`ns`)

| Workload      | `glibc_malloc` (p50/p99) | `mimalloc` (p50/p99) | `ThreadSavePool` (p50/p99) | vs glibc (p99) |
| ------------- | ------------------------ | -------------------- | -------------------------- | -------------- |
| Medium 8 KiB  | 52 / 82                  | 38 / 50              | 26 / 32                    | 2.56x          |
| Medium 64 KiB | 55 / 71                  | 37 / 48              | 33 / 58                    | 1.22x          |
| Medium 256 KiB| 82 / 152                 | 749 / 1,261          | 25 / 26                    | 5.85x          |
| Medium 512 KiB| 51 / 71                  | 828 / 2,495          | 32 / 36                    | 1.97x          |
| Huge 1 MiB    | 52 / 73                  | 718 / 770            | 307.5 us / 736.4 us        | ~0.0001x       |
| Huge 4 MiB    | 64 / 82                  | 1,124 / 2,153        | 602.7 us / 1.29 ms         | ~0.00006x      |
| Aligned 64B   | 27 / 41                  | 28 / 47              | 27 / 48                    | 0.85x          |
| Aligned 128B  | 26 / 47                  | 36 / 82              | 35 / 65                    | 0.72x          |

- `ThreadSavePool` beats both `glibc_malloc` and `mimalloc` on Medium `8/256/512 KiB` (`25–32 ns` p50).
- `Huge 1–4 MiB` is uncached in `ThreadSavePool` and calls `mmap` + `munmap` on every iteration, which explains the `307–603 us` cost. `glibc_malloc` raises `MMAP_THRESHOLD` dynamically and reuses the block in user space.

---

## 7. Thread Churn (`6T x 100 waves`) & Fragmentation (`200 MB` Swiss-Cheese)

| Test               | `glibc_malloc`       | `mimalloc`           | `ThreadSavePool`     |
| ------------------ | -------------------- | -------------------- | -------------------- |
| Churn 6T x 100     | 165 ns / +0 MB RSS   | 54 ns / +0 MB RSS    | 689 ns / +82 MB RSS  |
| Swiss-Cheese 200MB | 1.07x (trim 1.05x)   | 1.08x (trim 1.07x)   | 1.98x (trim 1.98x)   |

- `ThreadSavePool` has no `purgeCache()` / `madvise(MADV_DONTNEED)` yet, so RSS stays elevated after wave churn (`+82 MB`) and fragmented refills (`1.98x` vs `1.05–1.08x`).

---

## 8. `perf stat` (`dTLB` Pointer Chasing, 128 MiB Working Set, 4M Random Hops)

```bash
perf stat -e dTLB-load-misses,page-faults,LLC-load-misses,instructions,cycles \
  ./build/Linux/bench/tachyon_bench_allocators --section=5 --alloc=<malloc|mimalloc|pool>
```

| Counter (`cpu_core`) | `glibc_malloc` | `mimalloc` | `ThreadSavePool` |
| -------------------- | -------------- | ---------- | ---------------- |
| Latency (ns/hop)     | 141.40         | 125.28     | 126.48           |
| `dTLB-load-misses`   | 3,933,236      | 4,688      | 5,259            |
| `page-faults`        | 40,344         | 1,343      | 1,283            |
| `LLC-load-misses`    | 5,622,755      | 5,444,110  | 5,435,416        |
| Elapsed              | 0.785 s        | 0.641 s    | 0.657 s          |

- **What `perf` shows**: `ThreadSavePool` cuts `dTLB-load-misses` by **748x** vs `glibc_malloc` (`5,259` vs `3,933,236`) and `page-faults` by **31x** (`1,283` vs `40,344`) thanks to 2 MiB-aligned segments collapsing onto huge pages (matching `mimalloc`).
- **Note on E-cores (`cpu_atom`)**: `< 0.25%` active time in all three runs, ignored as noise.

---

## 9. Verification Status & Known Issues

- **GCC 16 `debug`**: 84 / 85 passed initially; after fixing `EBR` TLS auto-unregister, `ThreadSavePoolChurnWaves` passed under `ASan + UBSan + LSan` (`0` leaks, `0` UB).
- **Clang 23.1.5 `Release`**: 83 / 83 unit + stress tests passed in `0.50 s`.
- **Linearizability Checker (`tests/stress/LinearizabilityTest.cpp`)**: 4 / 4 checker self-tests (1 valid + 3 intentionally broken) and all 5 structures (`SPSCRingBuffer`, `MPMCRingBuffer`, `MSQueue`, `TreiberStack`, `FAAQueue<int64_t, 16>`) passed.
- **Open items**:
  1. `EBR.hpp` uses a single global `thread_local ThreadRecord* curThreadRecord` shared across `ThreadSavePool::ebr_` and the 42 `TreiberStack::ebr_` instances inside `abandonedQueue_[42]`; concurrent `pop()` + `deallocate()` from the same thread corrupts the record (observed in `gdb` during Section 7).
  2. `SeqLock.hpp` uses `std::atomic_thread_fence`, which GCC 16 rejects under `-fsanitize=thread -Werror=tsan`.
  3. `SPSCRingBuffer::tryPopBatch` does not refresh `write_index` when `cached_write_index_ != read_index` holds fewer than `n` items.
  4. `tests/genmc/` drivers (`spsc`, `seqlock`, `seqlock_broken_relaxed`, `mpmc`, `remote_mask`) are written, not executed (`docker` / `genmc` not installed on this machine).
  5. `perf c2c` HITM audit and `ThreadSavePool::purgeCache()` are not run/implemented yet.

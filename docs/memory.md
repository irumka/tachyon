# Tachyon Memory Benchmarks

Benchmarks from `./build/Linux/bench/tachyon_bench_memory` (`2026-11-30`) and `perf stat`.

## Test Machine & Setup

- **CPU**: 20 logical CPUs (hybrid P-cores + E-cores; L1d 48 KiB x10, L1i 32 KiB x10, L2 1280 KiB x10, L3 24 MiB)
- **Conditions**: System load average `6.10, 5.51, 4.88`; CPU scaling was enabled (`perf` showed ~3.3 GHz on P-cores, ~2.3 GHz on E-cores)
- **Runs**: 10 repetitions per test in Groups 1-4 (median CPU time shown below). Group 5 uses `batch=256`, `warmup=3000`, `samples=20000`.

---

## 1. Ping-Pong (`BM_G1_PingPong_*`)

Single-item alloc + free in warm cache.

| Allocator       | Median   | Throughput | vs malloc |
| --------------- | -------- | ---------- | --------- |
| `Arena`         | 0.926 ns | 1.079 G/s  | 9.32x     |
| `PoolAllocator` | 0.928 ns | 1.077 G/s  | 9.30x     |
| `MultiPool`     | 6.05 ns  | 165.3 M/s  | 1.43x     |
| `Malloc`        | 8.63 ns  | 115.9 M/s  | 1.00x     |
| `NewDelete`     | 11.1 ns  | 90.1 M/s   | 0.78x     |
| `ObjectPool`    | 11.6 ns  | 86.5 M/s   | 0.74x     |

- `Arena` and `PoolAllocator` both sit under 1 ns (~9.3x faster than `malloc`).
- `MultiPool` pays ~5 ns extra for size-class lookup.
- `ObjectPool` is slower than `malloc` and `new/delete` here.

---

## 2. Batch Scaling (`BM_G2_Batch_*`)

Sizes match ~64 B per item (`256` -> L1, `4096` -> L2, `131072` -> L3, `2097152` -> RAM).

| N         | Allocator       | Median     | Throughput | vs malloc |
| --------- | --------------- | ---------- | ---------- | --------- |
| 256       | `Arena`         | 240 ns     | 1.065 G/s  | 35.79x    |
| 256       | `PoolAllocator` | 762 ns     | 336.1 M/s  | 11.27x    |
| 256       | `MultiPool`     | 1,635 ns   | 156.5 M/s  | 5.25x     |
| 256       | `ObjectPool`    | 3,094 ns   | 82.8 M/s   | 2.78x     |
| 256       | `Malloc`        | 8,589 ns   | 29.8 M/s   | 1.00x     |
| 256       | `NewDelete`     | 9,049 ns   | 28.3 M/s   | 0.95x     |
| 4,096     | `PoolAllocator` | 17,579 ns  | 233.0 M/s  | 7.22x     |
| 4,096     | `Arena`         | 18,016 ns  | 227.4 M/s  | 7.05x     |
| 4,096     | `MultiPool`     | 31,636 ns  | 129.5 M/s  | 4.01x     |
| 4,096     | `ObjectPool`    | 55,617 ns  | 73.6 M/s   | 2.28x     |
| 4,096     | `Malloc`        | 126,940 ns | 32.3 M/s   | 1.00x     |
| 4,096     | `NewDelete`     | 137,457 ns | 29.8 M/s   | 0.92x     |
| 131,072   | `Arena`         | 699.7 us   | 187.3 M/s  | 4.53x     |
| 131,072   | `PoolAllocator` | 926.5 us   | 141.5 M/s  | 3.42x     |
| 131,072   | `MultiPool`     | 1,185.6 us | 110.6 M/s  | 2.67x     |
| 131,072   | `ObjectPool`    | 2,043.5 us | 64.1 M/s   | 1.55x     |
| 131,072   | `Malloc`        | 3,171.3 us | 41.3 M/s   | 1.00x     |
| 131,072   | `NewDelete`     | 3,658.1 us | 35.8 M/s   | 0.87x     |
| 2,097,152 | `Arena`         | 12.66 ms   | 165.9 M/s  | 5.43x     |
| 2,097,152 | `PoolAllocator` | 22.65 ms   | 92.6 M/s   | 3.04x     |
| 2,097,152 | `ObjectPool`    | 36.46 ms   | 57.5 M/s   | 1.89x     |
| 2,097,152 | `Malloc`        | 68.75 ms   | 30.5 M/s   | 1.00x     |
| 2,097,152 | `NewDelete`     | 79.67 ms   | 26.3 M/s   | 0.86x     |
| 2,097,152 | `MultiPool`     | ERROR      | -          | OOM       |

- `MultiPool` failed at 2M items (`Insufficient RAM for MultiPool(9, N)`).
- At 2M items, `Malloc` (11.2% CV) and `NewDelete` (29.1% CV) had heavy run-to-run jitter due to system load.

---

## 3. RAM Random Free (`N = 2,097,152`)

Random deallocation order across ~128 MiB (`BM_G2_RAM_RandomFree_*`).

| Allocator       | Median    | Throughput | vs malloc |
| --------------- | --------- | ---------- | --------- |
| `PoolAllocator` | 344.44 ms | 6.09 M/s   | 1.12x     |
| `Malloc`        | 384.91 ms | 5.45 M/s   | 1.00x     |

Random frees in RAM slow `PoolAllocator` down 15.2x (from 22.65 ms to 344.44 ms). Once the working set exceeds the 24 MiB L3 cache, DRAM misses dominate and `PoolAllocator` is only 12% faster than `malloc`.

---

## 4. Mixed Sizes (`N = 4,096`)

`BM_G3_MixedSizes_*`.

| Test        | Allocator   | Median    | Throughput | vs malloc |
| ----------- | ----------- | --------- | ---------- | --------- |
| Sequential  | `MultiPool` | 144.68 us | 28.31 M/s  | 2.60x     |
| Sequential  | `Malloc`    | 376.87 us | 10.87 M/s  | 1.00x     |
| Random Free | `MultiPool` | 128.10 us | 31.97 M/s  | 3.36x     |
| Random Free | `Malloc`    | 430.30 us | 9.52 M/s   | 1.00x     |

`MultiPool` is 2.6x-3.4x faster than `malloc`. Oddly, `MultiPool` ran ~11.5% faster in the `Random Free` test than in the sequential one.

---

## 5. Cold Start (`BM_G4_ColdStart_*`)

| N         | Allocator       | Median  | Throughput | vs malloc |
| --------- | --------------- | ------- | ---------- | --------- |
| 1,048,576 | `Arena`         | 11.2 ms | 93.33 M/s  | 3.54x     |
| 1,048,576 | `PoolAllocator` | 16.5 ms | 63.51 M/s  | 2.40x     |
| 1,048,576 | `Malloc`        | 39.6 ms | 26.60 M/s  | 1.00x     |
| 1,048,576 | `NewDelete`     | 43.1 ms | 24.34 M/s  | 0.92x     |
| 2,097,152 | `Arena`         | 23.2 ms | 90.31 M/s  | 3.53x     |
| 2,097,152 | `PoolAllocator` | 33.6 ms | 62.45 M/s  | 2.44x     |
| 2,097,152 | `Malloc`        | 82.0 ms | 25.57 M/s  | 1.00x     |
| 2,097,152 | `NewDelete`     | 95.5 ms | 21.97 M/s  | 0.86x     |

Both `Arena` and `PoolAllocator` scale linearly and add ~10.5-11 ms at 2M items over warm runs (first-touch page faults). `Malloc` had high variance here (19% CV at 2M).

---

## 6. Tail Latency (`ns`)

`batch=256, warmup=3000, samples=20000`.

| Workload           | Allocator       | p50   | p99    | p99.9   | max     |
| ------------------ | --------------- | ----- | ------ | ------- | ------- |
| L2 (256 KiB, 4K)   | `Arena`         | 3.86  | 5.73   | 22.30   | 307.41  |
| L2 (256 KiB, 4K)   | `PoolAllocator` | 4.59  | 6.71   | 22.63   | 246.06  |
| L2 (256 KiB, 4K)   | `MultiPool`     | 8.33  | 15.65  | 67.93   | 219.62  |
| L2 (256 KiB, 4K)   | `malloc/free`   | 29.38 | 53.05  | 214.48  | 395.84  |
| L2 (256 KiB, 4K)   | `new/delete`    | 31.77 | 59.61  | 245.97  | 1225.73 |
| L3 (8 MiB, 131K)   | `Arena`         | 4.52  | 8.24   | 44.84   | 255.06  |
| L3 (8 MiB, 131K)   | `PoolAllocator` | 6.60  | 23.29  | 61.34   | 300.66  |
| L3 (8 MiB, 131K)   | `MultiPool`     | 9.28  | 18.19  | 53.25   | 383.96  |
| L3 (8 MiB, 131K)   | `malloc/free`   | 24.95 | 54.74  | 222.88  | 344.57  |
| L3 (8 MiB, 131K)   | `new/delete`    | 27.05 | 58.56  | 217.02  | 376.16  |
| RAM (128 MiB, 2M)  | `Arena`         | 5.26  | 9.64   | 67.84   | 235.55  |
| RAM (128 MiB, 2M)  | `PoolAllocator` | 7.58  | 11.42  | 66.24   | 238.85  |
| RAM (128 MiB, 2M)  | `MultiPool`     | SKIP  | -      | -       | -       |
| RAM (128 MiB, 2M)  | `malloc/free`   | 21.95 | 54.65  | 208.30  | 524.43  |
| RAM (128 MiB, 2M)  | `new/delete`    | 24.65 | 53.44  | 1111.45 | 2125.41 |
| Mixed 16..4096 B   | `MultiPool`     | 29.80 | 56.10  | 118.88  | 277.70  |
| Mixed 16..4096 B   | `malloc/free`   | 68.77 | 127.56 | 320.98  | 642.41  |

- `Arena` keeps p99 under 10 ns across L2, L3, and RAM.
- `PoolAllocator` had a p99 bump in L3 (`23.29 ns` vs `11.42 ns` in RAM), likely background noise from unpinned threads.
- `new/delete` hits >1.1 us at p99.9 and >2.1 us max in RAM.

---

## 7. `perf stat` (`PoolAllocator`, Groups 1 & 2)

```bash
./build/Linux/bench/tachyon_bench_memory --benchmark_filter=BM_G[12]_.*PoolAllocator
```

| Counter               | cpu_core       | Notes                        |
| --------------------- | -------------- | ---------------------------- |
| Elapsed / task-clock  | 7.15s / 7.04s  | 6.72s user, 0.29s sys        |
| Context switches      | 0              | 0 CPU migrations             |
| Page faults           | 87,899         | 12,480 /sec (~343 MiB in 4K) |
| Cycles / Instructions | 23.0B / 53.6B  | 3.3 GHz avg, 2.3 IPC         |
| Branches / Misses     | 14.4B / 26.8M  | 0.2% branch miss rate        |
| L1d load misses       | 115.6M         | total L1d loads not measured |
| LLC loads / miss rate | 22.6M / 48.4%  | driven by 128 MiB RAM tests  |
| dTLB loads / miss     | 7.58B / 0.0%   | no TLB bottleneck            |
| Topdown L1            | 66.3% retiring | 33.7% backend, 0.1% bad spec |

- **What `perf` shows**: Branch prediction is practically perfect (0.2% misses) and frontend stalls are 0%. Almost all stalls (33.7% backend bound) come from memory accesses (48.4% L3 miss rate), mainly from the 128 MiB `RAM_RandomFree` test which accounts for roughly half of the 7.15s run.
- **Note on E-cores (`cpu_atom`)**: The process was barely active on E-cores (<1.5% counter active time: 2.3 GHz, 1.1 IPC, 66.7% backend bound), so `cpu_atom` numbers are heavily scaled noise.
- **Missing data**: No `malloc` `perf stat` baseline or `perf record` flamegraph was run yet.
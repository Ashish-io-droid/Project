# 🚀 In-Memory Cache System with Adaptive Eviction Policies

A high-performance, thread-safe in-memory cache implemented in **C++17** with three eviction policies (**LRU**, **LFU**, **ARC**) — all switchable at runtime via hot-swap. Every core data structure (doubly linked list, hash map) is built **from scratch** — no `std::list` or `std::set`.

> **Highlights**: O(1) get/put/evict · runtime policy hot-swap · per-shard locking · real hit-rate benchmarks · 162 unit tests

---

## 📋 Table of Contents

- [Architecture](#architecture)
- [Features](#features)
- [Project Structure](#project-structure)
- [Building](#building)
- [Quick Start — Interactive CLI](#quick-start--interactive-cli)
- [Running Benchmarks](#running-benchmarks)
- [Eviction Policies Deep Dive](#eviction-policies-deep-dive)
- [Thread Safety & Sharding](#thread-safety--sharding)
- [Hot-Swap Mechanism](#hot-swap-mechanism)
- [Testing](#testing)
- [Performance Results](#performance-results)

---

## Architecture

```
┌─────────────────────────────────────────────────────────────┐
│                      Client API                              │
│           get(key)  ·  put(key, val)  ·  remove(key)        │
└────────────────────────┬────────────────────────────────────┘
                         │
          ┌──────────────┴──────────────┐
          │                             │
   ┌──────┴──────┐            ┌────────┴────────┐
   │    Cache    │            │  ShardedCache   │
   │ (single)   │            │ (N independent  │
   │ std::mutex │            │  Cache shards)  │
   └──────┬──────┘            └────────┬────────┘
          │                             │
   ┌──────┴──────────────────────┐     │
   │  IEvictionPolicy<K>        │◄────┘
   │  (Strategy Pattern)        │
   ├────────────────────────────┤
   │ • LRUPolicy   — recency   │
   │ • LFUPolicy   — frequency │
   │ • ARCPolicy   — adaptive  │
   └────────────┬───────────────┘
                │
   ┌────────────┴───────────────┐
   │  Custom Data Structures    │
   │ • DoublyLinkedList<T>      │
   │ • HashMap<K,V>             │
   └────────────────────────────┘
```

---

## Features

| Feature | Description |
|---|---|
| **Three Eviction Policies** | LRU, LFU, ARC — all O(1) core operations |
| **Runtime Hot-Swap** | Switch policies without data loss using `onWarmInsert()` |
| **Thread-Safe Sharding** | N shards with per-shard mutex for near-linear scaling |
| **Observer Pattern** | `TelemetryCollector` with atomic counters + rolling window hit rate |
| **From-Scratch DSA** | Custom `DoublyLinkedList` and `HashMap` (no STL containers for core) |
| **Benchmark Suite** | Zipf workload generator, trace file loader, CSV export |
| **Interactive CLI** | Full REPL with create/put/get/swap/stats/bench commands |
| **162 Unit Tests** | Comprehensive coverage across 8 test suites |

---

## Project Structure

```
Project/
├── include/
│   ├── ds/
│   │   ├── doubly_linked_list.h     # Custom DLL with sentinel nodes
│   │   └── hash_map.h               # Separate-chaining hash map
│   ├── cache/
│   │   ├── eviction_policy.h        # IEvictionPolicy<K> interface
│   │   ├── policies/
│   │   │   ├── lru_policy.h         # Least Recently Used
│   │   │   ├── lfu_policy.h         # Least Frequently Used
│   │   │   └── arc_policy.h         # Adaptive Replacement Cache
│   │   ├── cache.h                  # Core Cache<K,V> engine
│   │   ├── cache_factory.h          # Factory + PolicyType enum
│   │   ├── cache_observer.h         # ICacheObserver interface
│   │   ├── telemetry_collector.h    # Concrete observer with metrics
│   │   └── sharded_cache.h          # Thread-safe sharded wrapper
│   └── benchmark/
│       ├── zipf_generator.h         # Zipf distribution generator
│       ├── trace_loader.h           # Plain text + CSV trace loader
│       └── benchmark_runner.h       # Full benchmark orchestrator
├── src/
│   ├── main.cpp                     # Interactive CLI demo
│   └── benchmark/
│       └── main.cpp                 # Benchmark executable
├── tests/
│   ├── test_doubly_linked_list.cpp  # 17 tests
│   ├── test_hash_map.cpp            # 16 tests
│   ├── test_lru.cpp                 # 22 tests
│   ├── test_lfu.cpp                 # 24 tests
│   ├── test_arc.cpp                 # 24 tests
│   ├── test_cache.cpp               # 24 tests
│   ├── test_hot_swap.cpp            # 13 tests
│   └── test_sharded_cache.cpp       # 22 tests
└── README.md
```

---

## Building

### Prerequisites

- C++17 compatible compiler (GCC 9+, Clang 10+, MSVC 2019+)
- POSIX threads (pthread) for multi-threaded features

### Compile Everything

```bash
# Interactive CLI Demo
g++ -std=c++17 -O2 -pthread -o cache_demo src/main.cpp -I include

# Benchmark Executable
g++ -std=c++17 -O2 -pthread -o benchmark src/benchmark/main.cpp -I include

# All Unit Tests
g++ -std=c++17 -O2 -o test_dll tests/test_doubly_linked_list.cpp -I include
g++ -std=c++17 -O2 -o test_hashmap tests/test_hash_map.cpp -I include
g++ -std=c++17 -O2 -o test_lru tests/test_lru.cpp -I include
g++ -std=c++17 -O2 -o test_lfu tests/test_lfu.cpp -I include
g++ -std=c++17 -O2 -o test_arc tests/test_arc.cpp -I include
g++ -std=c++17 -O2 -o test_cache tests/test_cache.cpp -I include
g++ -std=c++17 -O2 -o test_hot_swap tests/test_hot_swap.cpp -I include
g++ -std=c++17 -O2 -pthread -o test_sharded tests/test_sharded_cache.cpp -I include
```

---

## Quick Start — Interactive CLI

```bash
./cache_demo
```

```
╔══════════════════════════════════════════════════════════════╗
║              IN-MEMORY CACHE SYSTEM — INTERACTIVE DEMO      ║
╚══════════════════════════════════════════════════════════════╝

> create lru 5
  [OK] Created LRU cache with capacity 5

> put a 1
> put b 2
> put c 3
> put d 4
> put e 5
> put f 6
  [Evicted] Key 'a'
  [OK] f = 6 (size: 5/5)

> get b
  [HIT] b = 2

> swap arc
  [Swap] LRU → ARC
  [OK] Swapped LRU → ARC (5 keys preserved)

> stats
  ┌─────────────────────────────────────────────┐
  │ Policy: ARC    │  Size: 5/5                  │
  ├─────────────────────────────────────────────┤
  │ Total Hits:             1                   │
  │ Evictions:              1                   │
  │ Policy Swaps:           1                   │
  │ Cumulative Hit Rate:   50.00%               │
  └─────────────────────────────────────────────┘
```

### CLI Commands

| Command | Description |
|---|---|
| `create <lru\|lfu\|arc> <capacity>` | Create a new cache |
| `put <key> <value>` | Insert or update a key-value pair |
| `get <key>` | Retrieve a value (shows HIT/MISS) |
| `remove <key>` | Remove a key |
| `contains <key>` | Check if key exists |
| `swap <lru\|lfu\|arc>` | Hot-swap eviction policy |
| `stats` | Show telemetry dashboard |
| `keys` | List all cached keys |
| `clear` | Clear the cache |
| `bench` | Run a quick Zipf benchmark |
| `quit` | Exit |

---

## Running Benchmarks

```bash
# Default: Zipf(N=100000, s=0.8, 1M ops)
./benchmark

# Custom Zipf parameters
./benchmark --skew 1.0 --items 50000 --length 500000

# Load from trace file
./benchmark --trace data/access_log.txt

# Custom cache sizes + skip contention tests
./benchmark --sizes 100,500,1000,5000 --no-contention

# Export to specific CSV
./benchmark --csv results/my_benchmark.csv
```

### Sample Output

```
╔══════════════════════════════════════════════════╗
║           CACHE BENCHMARK SUITE                 ║
╚══════════════════════════════════════════════════╝

[1/4] Generating Zipf trace (N=1000, skew=0.8, length=10000)...
       Trace loaded: 10000 accesses, 975 unique keys, 90.2% reuse

[2/4] Running single-threaded benchmarks...
        LRU | cap=    50 | hit=25.59% | evictions=    7391 | 2454K ops/s
        LFU | cap=    50 | hit=36.97% | evictions=    6253 | 2654K ops/s
        ARC | cap=    50 | hit=35.55% | evictions=    6395 | 2877K ops/s
        LRU | cap=   200 | hit=51.27% | evictions=    4673 | 5021K ops/s
        LFU | cap=   200 | hit=56.80% | evictions=    4120 | 3742K ops/s
        ARC | cap=   200 | hit=55.52% | evictions=    4248 | 3649K ops/s

┌────────┬────────────┬──────────┬────────────┬─────────────┬────────────┐
│ Policy │ Cache Size │ Hit Rate │ Evictions  │ Memory (KB) │   Ops/sec  │
├────────┼────────────┼──────────┼────────────┼─────────────┼────────────┤
│ LRU    │         50 │   25.59% │       7391 │         3.2 │       2.5M │
│ LFU    │         50 │   36.97% │       6253 │         6.6 │       2.7M │
│ ARC    │         50 │   35.55% │       6395 │         8.0 │       2.9M │
└────────┴────────────┴──────────┴────────────┴─────────────┴────────────┘
```

---

## Eviction Policies Deep Dive

### LRU (Least Recently Used)

- **Idea**: Evict the key that hasn't been accessed for the longest time.
- **Data Structure**: Doubly linked list (MRU at head, LRU at tail) + hash map for O(1) node lookup.
- **Complexity**: O(1) get, O(1) put, O(1) evict.
- **Best for**: Temporal locality (recently accessed items likely to be accessed again).

### LFU (Least Frequently Used)

- **Idea**: Evict the key with the lowest access frequency. Ties broken by LRU order.
- **Data Structure**: Frequency-bucketed doubly linked lists + hash map. `min_freq_` tracks the minimum.
- **Complexity**: O(1) get, O(1) put, O(1) evict.
- **Best for**: Zipf/power-law workloads (popular items dominate).

### ARC (Adaptive Replacement Cache)

- **Idea**: Dynamically balances between recency (LRU) and frequency (LFU) using ghost lists.
- **Data Structure**: Four doubly linked lists (T1, T2, B1, B2) + hash maps + adaptive parameter `p`.
- **Complexity**: O(1) get, O(1) put, O(1) evict.
- **Adaptation**: Ghost hits on B1 → increase `p` (favor recency). Ghost hits on B2 → decrease `p` (favor frequency).
- **Best for**: Mixed/unknown workloads. Self-tuning with no manual configuration.

| Workload | LRU | LFU | ARC |
|---|---|---|---|
| Temporal locality | ✅ Best | ❌ Poor | ✅ Matches LRU |
| Zipf / frequency | ❌ Poor | ✅ Best | ✅ Matches LFU |
| Mixed / shifting | ❌ | ❌ | ✅ **Best** |
| Scan attack | ❌ Fails | ✅ Resists | ✅ **Resists** |

---

## Thread Safety & Sharding

### Single Cache
Each `Cache<K,V>` uses `std::mutex` for all operations (including `get()`, since `onAccess()` mutates policy internals).

### Sharded Cache
`ShardedCache<K,V>` distributes keys across N independent `Cache` instances:

```
key → std::hash<K>{}(key) % num_shards → shard[i]
```

Each shard has its own mutex. Two threads accessing **different shards** → **zero contention**.

```
ShardedCache(total_cap=1000, num_shards=8)

Shard 0: [Cache cap=125, mutex₀]
Shard 1: [Cache cap=125, mutex₁]   ← Thread A (no wait)
Shard 2: [Cache cap=125, mutex₂]
Shard 3: [Cache cap=125, mutex₃]   ← Thread B (no wait)
...
```

---

## Hot-Swap Mechanism

Switch eviction policies at runtime **without losing any data**:

```cpp
auto cache = CacheFactory::create<string, int>(PolicyType::LRU, 1000);
cache->put("a", 1);  // ... fill cache ...

// Hot-swap LRU → ARC (zero data loss)
cache->setPolicy(CacheFactory::createPolicy<string>(PolicyType::ARC, 1000));
// All 1000 entries preserved, now using ARC eviction
```

**How it works internally**:
1. Export all keys from old policy via `exportKeys()`
2. Replay keys into new policy via `onWarmInsert()` (no eviction triggered)
3. Swap the policy pointer
4. Notify observers of the swap

---

## Testing

### Run All Tests

```bash
./test_dll && ./test_hashmap && ./test_lru && ./test_lfu && \
./test_arc && ./test_cache && ./test_hot_swap && ./test_sharded
```

### Test Suite Summary

| Suite | Tests | Coverage |
|---|---|---|
| DoublyLinkedList | 17 | Push/pop, remove, move, iterators, move semantics |
| HashMap | 16 | CRUD, rehashing, collision chains, large-scale |
| LRU Policy | 22 | Eviction order, access promotion, warm insert, clone |
| LFU Policy | 24 | Frequency eviction, tie-breaking, min_freq tracking |
| ARC Policy | 24 | T1/T2 promotion, ghost hits, p-adaptation, REPLACE |
| Cache Engine | 24 | Factory, CRUD, telemetry, observer, multi-policy |
| Hot-Swap | 13 | All 6 policy permutations, data preservation, observer |
| Sharded Cache | 22 | Distribution, per-shard eviction, 3 multi-threaded tests |
| **Total** | **162** | **All passing ✅** |

---

## Performance Results

Benchmarked on Zipf(N=1000, s=0.8, 10K ops):

| Policy | Cache Size | Hit Rate | Evictions | Throughput |
|---|---|---|---|---|
| LRU | 50 | 25.6% | 7,391 | 2.5M ops/s |
| LFU | 50 | **37.0%** | 6,253 | 2.7M ops/s |
| ARC | 50 | 35.6% | 6,395 | 2.9M ops/s |
| LRU | 200 | 51.3% | 4,673 | 5.0M ops/s |
| LFU | 200 | **56.8%** | 4,120 | 3.7M ops/s |
| ARC | 200 | 55.5% | 4,248 | 3.6M ops/s |

**Key takeaway**: LFU excels on Zipf workloads. ARC closely tracks the best policy without configuration. LRU is fastest in raw throughput due to simpler data structures.

### Multi-threaded Scaling (4 threads)

| Policy | Global Lock | Sharded (8) | Speedup |
|---|---|---|---|
| LRU | 4.9M ops/s | 7.5M ops/s | **1.53×** |
| ARC | 4.1M ops/s | 6.3M ops/s | **1.54×** |

---

## Design Decisions

1. **`onInsert()` returns victim** — Merging eviction into `onInsert()` allows ARC to check ghost lists before deciding whom to evict, which is impossible with a separate `evict()` call.

2. **`std::mutex` for `get()`** — `onAccess()` mutates internal DLL state, so `shared_mutex` is insufficient. Sharding is the solution for read concurrency.

3. **`onWarmInsert()` for hot-swap** — A dedicated warm-up method avoids triggering eviction when replaying the Nth key into a capacity-N policy during hot-swap.

4. **Sentinel nodes in DLL** — Every real node has valid `prev`/`next` pointers, eliminating null-check branches in every operation.

5. **Rolling window with running counter** — `TelemetryCollector` maintains `window_hits_` to avoid O(N) recount on every operation.

---

## License

This project is for educational and demonstration purposes.

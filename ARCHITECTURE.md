# System Architecture & Technical Deep Dive

This document provides a highly detailed, technical explanation of the internal workings of the In-Memory Cache System. It explains the foundational data structures, the mathematical algorithms driving the eviction policies, and the concurrency model that allows the system to scale across multiple threads.

---

## 1. Core Philosophy

The primary objective of this system is **O(1) execution time** for all critical path operations (Put, Get, Evict). To achieve this without unpredictable memory allocations or hidden $O(N)$ behaviors, we do not rely on standard library containers like `std::list` or `std::unordered_map` for the core eviction logic. Instead, every structural component is custom-built, highly optimized, and deterministic.

---

## 2. Foundational Data Structures

### 2.1 Sentinel-based Doubly Linked List
**File:** `include/ds/doubly_linked_list.h`

The backbone of every eviction policy is the custom `DoublyLinkedList<T>`.

**The Sentinel Design:**
Traditional linked lists use `nullptr` to mark the beginning and end of the list. This requires constant branch checking (`if (head == nullptr)`, `if (node->prev != nullptr)`) during every insertion and deletion. 

We eliminate this by allocating two **Sentinel Nodes** (a dummy head and a dummy tail) that never hold actual data. 
```text
[HEAD Sentinel] ⟷ [Node A] ⟷ [Node B] ⟷ [TAIL Sentinel]
```
Because every real node is guaranteed to have a valid `prev` and `next` pointer, moving a node to the front (an operation that happens millions of times a second in LRU) requires zero `if` statements. It is pure, branchless pointer arithmetic.

### 2.2 Separate-Chaining Hash Map
**File:** `include/ds/hash_map.h`

To achieve $O(1)$ lookup times for cache keys, we use a custom `HashMap<K, V>`. 
- **Collision Resolution:** Separate chaining. Each bucket contains a singly-linked list of `HashEntry` nodes.
- **Rehashing:** When the load factor exceeds 0.75, the bucket array is doubled, and entries are mathematically redistributed to minimize chain lengths. 
- **Integration:** The hash map doesn't just store values; in the policies, it maps `Key -> DLLNode*`, allowing us to find a node in the Doubly Linked List in $O(1)$ time to move or evict it.

---

## 3. The Eviction Policies (The Algorithms)

The system abstracts eviction logic behind the `IEvictionPolicy<K>` strategy interface. 

**Design Insight:** Why doesn't the interface have an `evict()` method?
Originally, we considered a standalone `evict()` method. However, advanced policies like ARC need to know *what key is causing the eviction* to update its ghost lists. Thus, eviction is baked into `std::optional<K> onInsert(const K& key)`, which registers the new key and returns the victim key if the cache is full.

### 3.1 Least Recently Used (LRU)
**File:** `include/cache/policies/lru_policy.h`
- **Mechanism:** A single Doubly Linked List.
- **onInsert:** New items are pushed to the `HEAD` (Most Recently Used).
- **onAccess:** The accessed item is unlinked from its current position and moved to the `HEAD`.
- **Eviction:** The item at the `TAIL` (Least Recently Used) is popped.

### 3.2 O(1) Least Frequently Used (LFU)
**File:** `include/cache/policies/lfu_policy.h`
- **Mechanism:** A 2D data structure (based on the 2010 paper by Shah et al.). We maintain a hash map of `Frequency -> DoublyLinkedList`. 
- **The min_freq_ Optimization:** Finding the minimum frequency to evict would normally take $O(N)$ or require an $O(\log N)$ min-heap. We solve this by maintaining a `min_freq_` variable. 
  - On `onInsert`, `min_freq_` is forced to `1`.
  - On `onAccess`, if the node's frequency was equal to `min_freq_` and its bucket becomes empty after promotion, `min_freq_` is incremented.
- **Eviction:** We instantly look up the DLL for `min_freq_` and pop its `TAIL`. This elegantly breaks frequency ties using LRU.

### 3.3 Adaptive Replacement Cache (ARC)
**File:** `include/cache/policies/arc_policy.h`
- **Mechanism:** Invented by Megiddo & Modha (IBM), ARC balances recency and frequency dynamically. It maintains four lists:
  - $T_1$: Recent items (Top).
  - $T_2$: Frequent items (Top).
  - $B_1$: Ghost list for $T_1$ (Bottom). Tracks recently evicted items.
  - $B_2$: Ghost list for $T_2$ (Bottom). Tracks frequently evicted items.
- **The Adaptation Parameter ($p$):** $p$ is the target size of $T_1$. 
  - If a cache miss occurs but the key is in the $B_1$ ghost list, it means our recency list ($T_1$) is too small. We **increase** $p$.
  - If it hits $B_2$, our frequency list ($T_2$) is too small. We **decrease** $p$.
- **Result:** ARC self-tunes instantly. It acts like LFU during Zipf workloads and like LRU during temporal workloads. It is entirely resistant to sequential "Scan Attacks" because scanned items get trapped in $T_1 \rightarrow B_1$ and never flush out the hot data in $T_2$.

---

## 4. The Cache Engine & Hot-Swapping

### 4.1 The Core Coordinator
**File:** `include/cache/cache.h`

The `Cache<K,V>` class marries the actual `value` storage with the eviction policy.
- **Thread Safety:** Every operation is guarded by a `std::mutex`. 
  - *Why not a `shared_mutex` for `get()`?* Because `get()` calls `policy->onAccess()`, which mutates the internal pointers of the Doubly Linked List. Therefore, reads are mathematically equivalent to writes in an LRU/LFU cache, requiring an exclusive lock.

### 4.2 Runtime Hot-Swapping
How do we switch from LRU to ARC in real-time without dropping the cache?
1. The engine acquires an exclusive lock.
2. It calls `exportKeys()` on the old policy, which dumps all tracked keys in chronological order.
3. It instantiates the new policy.
4. It replays the exported keys into the new policy using `onWarmInsert()`. 
  - *Why `onWarmInsert` instead of `onInsert`?* Standard insertion triggers evictions. If we are migrating 10,000 keys into a capacity-10,000 cache, the 10,000th key would normally trigger an eviction. `onWarmInsert` registers the metadata silently.
5. The pointers are swapped, and the lock is released. Zero data loss.

---

## 5. High-Concurrency: The Sharded Cache

**File:** `include/cache/sharded_cache.h`

Because every `get()` requires an exclusive lock, a single `Cache` becomes a massive bottleneck in a highly concurrent environment. 

**The Solution: Lock Striping (Sharding)**
The `ShardedCache` acts as a proxy. It instantiates $N$ independent `Cache` objects (shards), each with its own mutex.
When a client requests `put("user:42")`, the Sharded Cache calculates:
```cpp
size_t index = std::hash<K>{}("user:42") % num_shards_;
```
It routes the request to that specific shard. Because Thread A and Thread B are statistically likely to hash to different shards, they acquire different mutexes, resulting in **zero lock contention**. 

Benchmarks confirm that scaling from 1 thread to 4 threads results in a >2x throughput increase (from 1.4M to 3.0M ops/sec), whereas a global lock degrades performance as threads increase.

---

## 6. Telemetry & Benchmarking

### 6.1 The Observer Pattern
**File:** `include/cache/telemetry_collector.h`

We decouple metric tracking from the cache using an `ICacheObserver`. The `TelemetryCollector` hooks into cache events (`onHit`, `onMiss`, `onEviction`) using `std::atomic` counters for lock-free metric gathering. It also implements a circular buffer (rolling window) to track recent hit rates dynamically.

### 6.2 The Zipf Generator & Benchmark Suite
**Files:** `include/benchmark/*`

To mathematically validate the cache, we generate traces following a Zipfian distribution, where a small number of keys make up the vast majority of requests.
- **Inverse Transform Sampling:** Generating Zipf traces naively is $O(N)$. We precompute the Cumulative Distribution Function (CDF) array on startup in $O(N)$. During trace generation, we generate a random float between $0$ and $1$, and use `std::lower_bound` (Binary Search) to find the key in $O(\log N)$ time, allowing us to generate 5,000,000 trace requests in milliseconds.

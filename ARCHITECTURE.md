# Exhaustive Technical Architecture & Function Logic Reference

This document serves as the ultimate technical reference for the In-Memory Cache System. It goes beyond high-level architecture and details the explicit algorithmic logic, policy rules, and function-by-function behaviors that drive the system.

---

## 1. The Core Strategy Interface: `IEvictionPolicy<K>`

At the heart of the system is the `IEvictionPolicy<K>` interface. This decouples the **what** (the key-value data) from the **how** (the rules dictating which key is evicted when memory is full).

### 1.1 Interface Methods & Their Logical Roles

*   `virtual void onAccess(const K& key)`: 
    *   **Trigger:** Called by the Cache Engine every time an existing key is successfully retrieved via `get()` or updated via `put()`.
    *   **Responsibility:** Updates the policy's internal metadata (e.g., moving a node to the front of a list, incrementing a frequency counter).
*   `virtual std::optional<K> onInsert(const K& key)`:
    *   **Trigger:** Called by the Cache Engine when a *new* key is inserted via `put()`.
    *   **Responsibility:** Registers the new key in the policy's tracking structures. **Crucially, it also handles eviction.** If the policy is at capacity, this function applies its specific mathematical rules to select a victim, removes the victim from its tracking structures, and returns the victim's key. The Cache Engine then deletes the victim's data.
*   `virtual void onWarmInsert(const K& key)`:
    *   **Trigger:** Called exclusively during a runtime **Hot-Swap**.
    *   **Responsibility:** Registers a key directly into the policy *without* triggering eviction. This allows a new policy to ingest 10,000 keys from an old policy without accidentally evicting itself during the transfer.
*   `virtual void remove(const K& key)`:
    *   **Trigger:** Called when a user explicitly deletes a key.
    *   **Responsibility:** Wipes all metadata associated with the key from the policy.
*   `virtual std::vector<K> exportKeys() const`:
    *   **Trigger:** Called during Hot-Swapping or CLI `keys` command.
    *   **Responsibility:** Dumps all tracked keys in a deterministic order (usually Least-Valuable to Most-Valuable) so they can be replayed into a new policy.

---

## 2. Policy 1: Least Recently Used (LRU)

**Philosophy:** Temporal locality. Keys accessed recently are most likely to be accessed again.

### 2.1 Internal Data Structures
*   `DoublyLinkedList<K> list_`: Maintains the recency order. The `HEAD` is the Most Recently Used (MRU). The `TAIL` is the Least Recently Used (LRU).
*   `HashMap<K, DLLNode<K>*> key_to_node_`: Provides $O(1)$ lookup to find where a key is inside the linked list.

### 2.2 Function-by-Function Logic

#### `onAccess(key)`
1. Look up the key in `key_to_node_`.
2. Call `list_.moveToFront(node)`. 
   * *Optimization:* The DLL checks `if (node->prev == head_) return;` to avoid doing pointer swaps if the node is already at the MRU position.

#### `onInsert(key)`
1. **Eviction Check:** If `size == capacity`:
   * Identify the victim: `victim_key = list_.back()->data` (the node just before the `TAIL` sentinel).
   * Pop the victim: `list_.popBack()`.
   * Remove victim from map: `key_to_node_.remove(victim_key)`.
2. **Insertion:**
   * Push the new key to the MRU position: `node = list_.pushFront(key)`.
   * Add to map: `key_to_node_.insert(key, node)`.
3. Return `victim_key` (or `std::nullopt` if no eviction occurred).

---

## 3. Policy 2: O(1) Least Frequently Used (LFU)

**Philosophy:** Popularity. Keys accessed the most total times are most likely to be accessed again.
**Algorithmic Challenge:** A naive LFU requires scanning all keys to find the minimum frequency ($O(N)$) or maintaining a Min-Heap ($O(\log N)$). We implement the $O(1)$ algorithm by Shah et al.

### 3.1 Internal Data Structures
*   `HashMap<size_t, DoublyLinkedList*> freq_to_list_`: Maps a frequency integer (e.g., `5`) to a Doubly Linked List containing all keys that have been accessed exactly 5 times.
*   `HashMap<K, DLLNode*> key_to_node_`: $O(1)$ lookup for a key's node.
*   `size_t min_freq_`: An integer tracking the current lowest frequency in the cache.

### 3.2 Function-by-Function Logic

#### `onAccess(key)`
1. Find the node via `key_to_node_`. Retrieve its current frequency `f = node->freq`.
2. Unlink the node from the DLL at `freq_to_list_[f]`.
3. **The Core Trick:** If `freq_to_list_[f]` is now empty, AND `f == min_freq_`, we increment `min_freq_++`. This guarantees we never have to search for the new minimum.
4. Increment the node's frequency to `f + 1`.
5. Insert the node at the `HEAD` of the DLL at `freq_to_list_[f + 1]`.

#### `onInsert(key)`
1. **Eviction Check:** If `size == capacity`:
   * Look up the DLL for `min_freq_`.
   * The victim is the `TAIL` of this list (this gracefully breaks frequency ties using LRU logic).
   * Unlink victim, remove from maps.
2. **Insertion:**
   * The new key has a frequency of `1`.
   * **Crucial Step:** Force `min_freq_ = 1` (since a new key with freq 1 is guaranteed to be the lowest).
   * Insert new key at the `HEAD` of `freq_to_list_[1]`.
3. Return the victim.

---

## 4. Policy 3: Adaptive Replacement Cache (ARC)

**Philosophy:** Self-tuning. Dynamically shifts cache space between Recency and Frequency based on the incoming workload. Resistant to "Scan Attacks".

### 4.1 Internal Data Structures
ARC maintains 4 separate lists (using our custom Doubly Linked Lists) and a floating parameter `p`:
*   `T1` (Top 1): Keys accessed exactly once recently (Recency).
*   `T2` (Top 2): Keys accessed multiple times (Frequency).
*   `B1` (Bottom 1): Ghost list of keys evicted from `T1`. Contains no data, just keys.
*   `B2` (Bottom 2): Ghost list of keys evicted from `T2`. Contains no data, just keys.
*   `p` (Target size for T1): Adapts continuously. $0 \le p \le capacity$.

### 4.2 The `replace()` Internal Function (The Eviction Engine)
Before ARC inserts a new key, if the cache is full, it must evict something. It calls the private `replace(key)` function:
1. **Rule:** Should we evict from Recency (`T1`) or Frequency (`T2`)?
2. If `T1` is larger than our target `p` (i.e., $|T1| > p$), OR (the incoming key is in `B2` AND $|T1| == p$):
   * We have too much recency data. Evict the LRU item (tail) from `T1`.
   * Move the evicted item's key into the MRU (head) of `B1`.
3. Else:
   * We have too much frequency data. Evict the LRU item (tail) from `T2`.
   * Move the evicted item's key into the MRU (head) of `B2`.

### 4.3 Function-by-Function Logic

#### `onAccess(key)`
1. The key was found in either `T1` or `T2`.
2. In either case, remove it from its current list and push it to the MRU (head) of `T2`. (A second access proves it is a frequent item).

#### `onInsert(key)`
*Case A: Key is in Ghost List B1 (A "Phantom Hit")*
1. This means the key *was* in `T1`, got evicted, and now the user wants it again. This proves our Recency list (`T1`) was too small.
2. **Adapt:** Increase `p`: `p = min(capacity, p + max(1, |B2| / |B1|))`.
3. Call `replace(key)` to evict an item to make room.
4. Remove key from `B1`, insert key data into `T2` (it has now been seen twice).

*Case B: Key is in Ghost List B2 (A "Phantom Hit")*
1. This means the key *was* in `T2`, got evicted, and is wanted again. This proves our Frequency list (`T2`) was too small.
2. **Adapt:** Decrease `p`: `p = max(0, p - max(1, |B1| / |B2|))`.
3. Call `replace(key)` to evict an item.
4. Remove key from `B2`, insert key data into `T2`.

*Case C: Key is entirely new (A True Miss)*
1. If the cache is full ($|T1| + |T2| == capacity$), call `replace(key)` to evict.
2. Insert the new key into the MRU (head) of `T1` (since it has only been seen once).
3. Ensure Ghost Lists don't grow infinitely: If $|B1| + |B2| > capacity$, pop the LRU items from the ghost lists.

---

## 5. The Cache Engine Coordinator: `Cache<K, V>`

The `Cache` class handles data storage (`storage_` hash map), Thread Synchronization, and Observer notification.

### 5.1 Concurrency Rules (`get` and `put`)
*   **Rule:** Both `get()` and `put()` utilize a `std::lock_guard<std::mutex>`.
*   **Why `get()` requires an exclusive lock:** Retrieving a value is mathematically a "read" operation, but in caching, it triggers `policy_->onAccess()`. This function mutates the internal Doubly Linked Lists (moving nodes to the head). If two threads call `get()` simultaneously, they will corrupt the DLL pointers. Thus, reads require exclusive write-locks.

### 5.2 The Hot-Swap Algorithm (`setPolicy`)
1. Lock the mutex exclusively.
2. Store `policy_->exportKeys()`. This guarantees we extract keys from least-valuable to most-valuable.
3. Instantiate the new policy.
4. Loop through the exported keys, calling `new_policy->onWarmInsert(key)`.
5. Reassign `policy_ = std::move(new_policy)`.
*Data safety is guaranteed because the `storage_` map (the actual values) is never touched or cleared during this process.*

---

## 6. Sharding and Thread Safety: `ShardedCache<K,V>`

Because the Cache Engine requires exclusive locks for `get()`, high concurrency environments (like web servers) will experience severe lock contention, degrading performance drastically. 

### 6.1 The Sharding Algorithm
The `ShardedCache` distributes the workload across $N$ entirely independent `Cache` objects.

*   **Capacity Distribution:** If capacity is `10` and shards is `3`:
    *   `base_capacity = 10 / 3 = 3`
    *   `remainder = 10 % 3 = 1`
    *   Shard 0 gets `3 + 1 = 4`. Shards 1 and 2 get `3`.
*   **Routing Logic (`shardIndex`):**
    ```cpp
    size_t index = std::hash<K>{}(key) % num_shards_;
    ```
    Every `get`, `put`, or `remove` hashes the key to deterministically route it to a specific shard. 
*   **Concurrency Result:** Thread A requesting "User1" routes to Shard 0. Thread B requesting "User2" routes to Shard 1. They acquire different mutexes. Lock contention drops to near zero, resulting in near-linear multi-core scaling.

---

## 7. The Foundation: Custom Data Structures

### 7.1 Doubly Linked List Mechanics
*   `pushFront(val)`: Creates a new node. Links it between `HEAD` sentinel and `HEAD->next`. Returns the pointer. Time: $O(1)$.
*   `moveToFront(node)`: Unlinks node (stitches `node->prev` to `node->next`). Relinks it between `HEAD` and `HEAD->next`. No memory allocation occurs. Time: $O(1)$.
*   `remove(node)`: Unlinks the node and calls `delete`. Time: $O(1)$.

### 7.2 Hash Map Mechanics
*   `insert(key, val)`: Computes `hash(key) % capacity`. Traverses the singly-linked list at that bucket. If found, updates. If not, pushes a new `HashEntry` to the head of the chain.
*   `rehash()`: Triggered when `size / capacity > 0.75`. Allocates an array twice the size. Traverses all old chains, recalculates the modulo, and moves the existing `HashEntry` pointers to the new chains without re-allocating node memory.

---

## 8. Telemetry and Benchmarking

### 8.1 Rolling Hit Rate (Circular Buffer)
The `TelemetryCollector` tracks the last $N$ operations (e.g., 10,000) to provide a real-time hit rate that reacts to workload changes, as opposed to a lifetime average.
*   It uses a `std::vector<bool> window_` as a circular buffer.
*   An atomic integer `window_pos_` tracks the write head.
*   To avoid an $O(N)$ sum every time the user requests the hit rate, it maintains a running `window_hits_` counter. When the write head wraps around, it subtracts the old boolean value at that position before overwriting it.

### 8.2 Zipf Generation (Inverse Transform Sampling)
To simulate real-world internet traffic, we generate requests using a Zipfian distribution, where item 1 is requested twice as often as item 2.
*   **Math:** $P(r) = \frac{1/r^s}{H_{N,s}}$ where $H$ is the Harmonic number.
*   **Generation:** In the constructor, we precompute a Cumulative Distribution Function (CDF) array of size $N$. Time: $O(N)$.
*   **Sampling:** During benchmark execution, we generate a random float $[0, 1)$. We use `std::lower_bound` (binary search) to find the insertion point in the CDF array. This allows us to generate Zipfian requests in blazing-fast $O(\log N)$ time.

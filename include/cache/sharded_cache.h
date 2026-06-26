#pragma once

/// @file sharded_cache.h
/// @brief Thread-safe sharded cache — distributes keys across N independent
///        Cache instances, each with its own mutex, for near-linear scaling.
///
/// Architecture
/// =============
///   ShardedCache(total_cap=12, num_shards=4)
///
///   ┌─────────────────────────────────────────────────┐
///   │                ShardedCache                     │
///   │                                                 │
///   │  key → hash(key) % 4 → shard_index             │
///   │                                                 │
///   │  ┌──────────┐  ┌──────────┐  ┌──────────┐  ┌──────────┐
///   │  │ Shard 0  │  │ Shard 1  │  │ Shard 2  │  │ Shard 3  │
///   │  │ cap=3    │  │ cap=3    │  │ cap=3    │  │ cap=3    │
///   │  │ [mutex]  │  │ [mutex]  │  │ [mutex]  │  │ [mutex]  │
///   │  │ [policy] │  │ [policy] │  │ [policy] │  │ [policy] │
///   │  │ [storage]│  │ [storage]│  │ [storage]│  │ [storage]│
///   │  └──────────┘  └──────────┘  └──────────┘  └──────────┘
///   └─────────────────────────────────────────────────┘
///
/// Concurrency Benefit
/// ====================
///   Two threads accessing different shards → ZERO lock contention
///   Two threads accessing same shard → one waits (but only for that shard)
///   Expected throughput: ~N× single-threaded (N = min(threads, shards))
///
/// Capacity Distribution
/// ======================
///   base_cap = total_capacity / num_shards
///   remainder = total_capacity % num_shards
///   First `remainder` shards get (base_cap + 1), rest get base_cap
///   Example: total=10, shards=3 → shard[0]=4, shard[1]=3, shard[2]=3

#include "cache.h"
#include "cache_factory.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

template<typename K, typename V>
class ShardedCache {
private:
    size_t num_shards_;
    size_t total_capacity_;

    /// Each shard is an independent Cache<K,V> with its own mutex and policy.
    std::vector<std::unique_ptr<Cache<K, V>>> shards_;

    /// @brief Determine which shard owns a key — O(1).
    ///
    /// Uses std::hash<K> for consistent routing. The same key always maps
    /// to the same shard, so get/put/remove for a key always hit the same shard.
    size_t shardIndex(const K& key) const {
        return std::hash<K>{}(key) % num_shards_;
    }

public:
    // =========================================================================
    // Construction
    // =========================================================================

    /// @brief Create a sharded cache.
    ///
    /// @param total_capacity  Total capacity across all shards.
    /// @param num_shards      Number of shards (recommend: power of 2, ≥ 2× threads).
    /// @param policy_factory  Function that creates a policy given a shard capacity.
    ///                        Called once per shard.
    ///
    /// Example:
    /// @code
    ///   ShardedCache<string, int> sc(1000, 8,
    ///       [](size_t cap) { return std::make_unique<LRUPolicy<string>>(cap); });
    /// @endcode
    ShardedCache(
        size_t total_capacity,
        size_t num_shards,
        std::function<std::unique_ptr<IEvictionPolicy<K>>(size_t)> policy_factory)
        : num_shards_(num_shards), total_capacity_(total_capacity)
    {
        if (num_shards == 0) {
            throw std::invalid_argument("ShardedCache requires at least 1 shard");
        }
        
        size_t base_cap = total_capacity / num_shards;
        size_t remainder = total_capacity % num_shards;

        shards_.reserve(num_shards);
        for (size_t i = 0; i < num_shards; ++i) {
            // First `remainder` shards get an extra entry
            size_t shard_cap = base_cap + (i < remainder ? 1 : 0);
            auto policy = policy_factory(shard_cap);
            shards_.push_back(
                std::make_unique<Cache<K, V>>(shard_cap, std::move(policy)));
        }
    }

    // Delete copy (contains unique_ptrs)
    ShardedCache(const ShardedCache&) = delete;
    ShardedCache& operator=(const ShardedCache&) = delete;

    // =========================================================================
    // Core API — delegates to the appropriate shard
    // =========================================================================

    /// @brief Look up a key — routes to the correct shard.
    ///
    /// Only the target shard's mutex is acquired. Other shards remain
    /// available for concurrent access.
    std::optional<V> get(const K& key) {
        return shards_[shardIndex(key)]->get(key);
    }

    /// @brief Insert or update a key-value pair — routes to the correct shard.
    void put(const K& key, const V& value) {
        shards_[shardIndex(key)]->put(key, value);
    }

    /// @brief Remove a key — routes to the correct shard.
    bool remove(const K& key) {
        return shards_[shardIndex(key)]->remove(key);
    }

    /// @brief Check if a key exists — routes to the correct shard.
    bool contains(const K& key) const {
        return shards_[shardIndex(key)]->contains(key);
    }

    // =========================================================================
    // Aggregate queries
    // =========================================================================

    /// @brief Total entries across all shards.
    size_t size() const {
        size_t total = 0;
        for (const auto& shard : shards_) {
            total += shard->size();
        }
        return total;
    }

    /// @brief Total capacity across all shards.
    size_t totalCapacity() const {
        return total_capacity_;
    }

    /// @brief Number of shards.
    size_t numShards() const {
        return num_shards_;
    }

    /// @brief Total memory overhead across all shards.
    size_t memoryOverhead() const {
        size_t total = 0;
        for (const auto& shard : shards_) {
            total += shard->memoryOverhead();
        }
        return total;
    }

    /// @brief Get a specific shard's size (useful for distribution analysis).
    size_t shardSize(size_t shard_idx) const {
        return shards_[shard_idx]->size();
    }

    /// @brief Get a specific shard's capacity.
    size_t shardCapacity(size_t shard_idx) const {
        return shards_[shard_idx]->capacity();
    }

    // =========================================================================
    // Hot-swap — swap policy across ALL shards
    // =========================================================================

    /// @brief Hot-swap the eviction policy for every shard.
    ///
    /// Each shard is swapped independently using its own lock — no global lock.
    /// While shard[i] is being swapped, other shards remain available.
    ///
    /// @param policy_factory  Function that creates a new policy given a capacity.
    void setPolicy(
        std::function<std::unique_ptr<IEvictionPolicy<K>>(size_t)> policy_factory)
    {
        for (size_t i = 0; i < num_shards_; ++i) {
            shards_[i]->setPolicy(policy_factory(shards_[i]->capacity()));
        }
    }

    /// @brief Get the policy name (from shard 0 — all shards use the same type).
    std::string policyName() const {
        return shards_[0]->policyName();
    }

    // =========================================================================
    // Observer support — add/remove observer to/from ALL shards
    // =========================================================================

    /// @brief Add an observer to all shards.
    ///
    /// The observer receives callbacks from every shard. If you need
    /// per-shard telemetry, add different observers to individual shards.
    void addObserver(ICacheObserver* observer) {
        for (auto& shard : shards_) {
            shard->addObserver(observer);
        }
    }

    /// @brief Remove an observer from all shards.
    void removeObserver(ICacheObserver* observer) {
        for (auto& shard : shards_) {
            shard->removeObserver(observer);
        }
    }
};

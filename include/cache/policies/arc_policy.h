#pragma once

/// @file arc_policy.h
/// @brief Adaptive Replacement Cache (ARC) — O(1) self-tuning eviction policy.
///
/// Based on: Megiddo & Modha, "ARC: A Self-Tuning, Low Overhead Replacement
/// Cache", FAST '03.
///
/// Conceptual Model
/// =================
///   Total cache capacity = c
///
///                             p (adaptive target for |T1|)
///                       ◄────────────────────►
///   ┌────────────────────────────────────────────────┐
///   │              CACHE (≤ c entries)                │
///   │   ┌─────────────┐  ┌────────────────────────┐  │
///   │   │     T1       │  │          T2            │  │
///   │   │  (recency)   │  │      (frequency)       │  │
///   │   │  seen once   │  │      seen ≥ 2x         │  │
///   │   └─────────────┘  └────────────────────────┘  │
///   └────────────────────────────────────────────────┘
///
///   ┌────────────────────────────────────────────────┐
///   │         GHOST LISTS (keys only, no values)     │
///   │   ┌─────────────┐  ┌────────────────────────┐  │
///   │   │     B1       │  │          B2            │  │
///   │   │  ghosts of   │  │    ghosts of           │  │
///   │   │  T1 evictions│  │    T2 evictions        │  │
///   │   └─────────────┘  └────────────────────────┘  │
///   └────────────────────────────────────────────────┘
///
///   Constraints:
///     |T1| + |T2| ≤ c           (actual cache)
///     |T1| + |B1| ≤ c           (recency history)
///     |T1| + |T2| + |B1| + |B2| ≤ 2c
///
/// Algorithm Cases (on onInsert for key x)
/// ========================================
///   Case 2: x ∈ B1 (ghost hit) → increase p, REPLACE, move x: B1→T2
///   Case 3: x ∈ B2 (ghost hit) → decrease p, REPLACE, move x: B2→T2
///   Case 4: x ∉ (T1∪T2∪B1∪B2) → manage directory sizes, REPLACE, add x→T1
///
/// On onAccess (x already in cache):
///   Case 1a: x ∈ T1 → remove from T1, move to MRU of T2 (promotion)
///   Case 1b: x ∈ T2 → moveToFront in T2 (refresh)
///
/// REPLACE(x, in_B2) — Eviction Subroutine
/// =========================================
///   if |T1| > 0 AND (|T1| > p  OR  (in_B2 AND |T1| == p)):
///     evict LRU of T1 → ghost into B1
///   else:
///     evict LRU of T2 → ghost into B2
///
/// Data Structures (all from scratch)
/// ====================================
///   4 × DoublyLinkedList<K>     — T1, T2, B1, B2
///   4 × HashMap<K, DLLNode<K>*> — one per list for O(1) lookup

#include "cache/eviction_policy.h"
#include "ds/doubly_linked_list.h"
#include "ds/hash_map.h"

#include <algorithm>   // std::min, std::max
#include <cmath>       // std::max (for double)
#include <memory>
#include <optional>
#include <string>
#include <vector>

template<typename K>
class ARCPolicy : public IEvictionPolicy<K> {
private:
    size_t c_;       ///< Cache capacity (max entries in T1+T2)
    double p_;       ///< Adaptive parameter: target size for T1

    // =========================================================================
    // The four lists
    // =========================================================================

    /// T1: Recently seen items (accessed exactly once since entering cache).
    /// Head = MRU, Tail = LRU.
    DoublyLinkedList<K> T1_;
    HashMap<K, DLLNode<K>*> T1_map_;

    /// T2: Frequently seen items (accessed ≥ 2 times since entering cache).
    /// Head = MRU, Tail = LRU.
    DoublyLinkedList<K> T2_;
    HashMap<K, DLLNode<K>*> T2_map_;

    /// B1: Ghost list — keys recently evicted FROM T1.
    /// Contains only keys (no values). Used to detect that T1 should be bigger.
    DoublyLinkedList<K> B1_;
    HashMap<K, DLLNode<K>*> B1_map_;

    /// B2: Ghost list — keys recently evicted FROM T2.
    /// Contains only keys (no values). Used to detect that T2 should be bigger.
    DoublyLinkedList<K> B2_;
    HashMap<K, DLLNode<K>*> B2_map_;

    // =========================================================================
    // REPLACE — the core eviction subroutine
    // =========================================================================

    /// @brief Make room for one entry by evicting from T1 or T2.
    ///
    /// The decision depends on:
    ///   - p (adaptive target for |T1|)
    ///   - Whether the incoming key was found in B2 (in_B2)
    ///
    /// If T1 is bigger than target → evict from T1 (shrink recency list)
    /// Otherwise → evict from T2 (shrink frequency list)
    ///
    /// The evicted key is "ghosted" into B1 or B2 (kept as metadata for
    /// future adaptation, but its value is removed from cache storage).
    ///
    /// @param in_B2  True if the incoming key was found in B2 (ghost hit on T2 side)
    /// @return       The evicted key (the cache engine removes its value from storage)
    K replace(bool in_B2) {
        K victim;

        if (T1_.size() > 0 &&
            (static_cast<double>(T1_.size()) > p_ ||
             (in_B2 && static_cast<double>(T1_.size()) == p_))) {
            // Evict LRU of T1 → ghost into B1
            DLLNode<K>* lru_node = T1_.back();
            victim = lru_node->data;
            T1_.remove(lru_node);
            T1_map_.remove(victim);

            // Ghost the victim into B1
            DLLNode<K>* ghost_node = B1_.pushFront(victim);
            B1_map_.insert(victim, ghost_node);
        } else {
            // Evict LRU of T2 → ghost into B2
            DLLNode<K>* lru_node = T2_.back();
            victim = lru_node->data;
            T2_.remove(lru_node);
            T2_map_.remove(victim);

            // Ghost the victim into B2
            DLLNode<K>* ghost_node = B2_.pushFront(victim);
            B2_map_.insert(victim, ghost_node);
        }

        return victim;
    }

public:
    // =========================================================================
    // Construction
    // =========================================================================

    /// @brief Create an ARC policy with the given cache capacity.
    /// @param cap  Maximum number of entries in the cache (|T1| + |T2| ≤ cap).
    explicit ARCPolicy(size_t cap)
        : c_(cap), p_(0.0),
          T1_(), T1_map_(cap > 0 ? cap * 2 : 16),
          T2_(), T2_map_(cap > 0 ? cap * 2 : 16),
          B1_(), B1_map_(cap > 0 ? cap * 2 : 16),
          B2_(), B2_map_(cap > 0 ? cap * 2 : 16) {}

    // =========================================================================
    // IEvictionPolicy<K> — Core lifecycle
    // =========================================================================

    /// @brief Handle a cache hit on an existing key — O(1).
    ///
    /// Case 1a: If key ∈ T1 → promote to MRU of T2 (it's now "frequent")
    /// Case 1b: If key ∈ T2 → moveToFront in T2 (refresh recency within T2)
    ///
    /// @param key  An existing key that was just accessed (cache hit).
    void onAccess(const K& key) override {
        // Case 1a: key is in T1 → promote to T2
        DLLNode<K>** t1_ptr = T1_map_.tryGet(key);
        if (t1_ptr != nullptr) {
            T1_.remove(*t1_ptr);
            T1_map_.remove(key);

            DLLNode<K>* node = T2_.pushFront(key);
            T2_map_.insert(key, node);
            return;
        }

        // Case 1b: key is in T2 → just refresh position
        DLLNode<K>** t2_ptr = T2_map_.tryGet(key);
        if (t2_ptr != nullptr) {
            T2_.moveToFront(*t2_ptr);
            return;
        }

        // Key not in T1 or T2 — this shouldn't happen if the cache engine
        // only calls onAccess() for existing keys. No-op for safety.
    }

    /// @brief Handle a cache miss (new key insertion) — O(1).
    ///
    /// Implements Cases 2, 3, and 4 of the ARC algorithm.
    /// Checks ghost lists, adapts p, runs REPLACE if needed, and registers
    /// the new key in the appropriate list.
    ///
    /// @param key  The new key being inserted.
    /// @return     The evicted key, or std::nullopt if no eviction was needed.
    std::optional<K> onInsert(const K& key) override {
        // ==================================================================
        // CASE 2: key ∈ B1 (ghost hit — recently evicted from T1)
        // ==================================================================
        // Meaning: we evicted this key from T1 too soon → increase p
        //          (give T1 more space, favor recency)
        DLLNode<K>** b1_ptr = B1_map_.tryGet(key);
        if (b1_ptr != nullptr) {
            // Adapt p: increase (favor recency)
            double delta1 = std::max(1.0,
                static_cast<double>(B2_.size()) / std::max(B1_.size(), static_cast<size_t>(1)));
            p_ = std::min(p_ + delta1, static_cast<double>(c_));

            // REPLACE — make room in the cache
            std::optional<K> victim = std::nullopt;
            if (T1_.size() + T2_.size() >= c_) {
                victim = replace(/*in_B2=*/false);
            }

            // Move key from B1 to MRU of T2 (it's now seen twice → frequent)
            B1_.remove(*b1_ptr);
            B1_map_.remove(key);

            DLLNode<K>* node = T2_.pushFront(key);
            T2_map_.insert(key, node);

            return victim;
        }

        // ==================================================================
        // CASE 3: key ∈ B2 (ghost hit — recently evicted from T2)
        // ==================================================================
        // Meaning: we evicted this key from T2 too soon → decrease p
        //          (give T2 more space, favor frequency)
        DLLNode<K>** b2_ptr = B2_map_.tryGet(key);
        if (b2_ptr != nullptr) {
            // Adapt p: decrease (favor frequency)
            double delta2 = std::max(1.0,
                static_cast<double>(B1_.size()) / std::max(B2_.size(), static_cast<size_t>(1)));
            p_ = std::max(p_ - delta2, 0.0);

            // REPLACE — make room in the cache
            std::optional<K> victim = std::nullopt;
            if (T1_.size() + T2_.size() >= c_) {
                victim = replace(/*in_B2=*/true);
            }

            // Move key from B2 to MRU of T2 (it's a frequent item)
            B2_.remove(*b2_ptr);
            B2_map_.remove(key);

            DLLNode<K>* node = T2_.pushFront(key);
            T2_map_.insert(key, node);

            return victim;
        }

        // ==================================================================
        // CASE 4: key ∉ T1 ∪ T2 ∪ B1 ∪ B2 (complete miss)
        // ==================================================================
        std::optional<K> victim = std::nullopt;
        size_t t1_size = T1_.size();
        size_t b1_size = B1_.size();
        size_t t2_size = T2_.size();
        size_t b2_size = B2_.size();

        if (t1_size + b1_size == c_) {
            // SUB-CASE 4A: Recency directory (T1+B1) is full
            if (t1_size < c_) {
                // Discard oldest ghost from B1 to make room in directory
                DLLNode<K>* old_ghost = B1_.back();
                B1_map_.remove(old_ghost->data);
                B1_.remove(old_ghost);

                // If cache is full, REPLACE to make room for the actual entry
                if (t1_size + t2_size >= c_) {
                    victim = replace(/*in_B2=*/false);
                }
            } else {
                // T1 alone fills the entire cache (|T1| == c, |B1| == 0)
                // Evict LRU of T1 directly — no ghosting (B1 is full/at limit)
                DLLNode<K>* lru_node = T1_.back();
                victim = lru_node->data;
                T1_.remove(lru_node);
                T1_map_.remove(victim.value());
            }
        } else if (t1_size + b1_size < c_) {
            // SUB-CASE 4B: Directory has room
            size_t total_all = t1_size + t2_size + b1_size + b2_size;
            if (total_all >= c_) {
                if (total_all == 2 * c_) {
                    // Total directory at maximum — discard oldest ghost from B2
                    DLLNode<K>* old_ghost = B2_.back();
                    B2_map_.remove(old_ghost->data);
                    B2_.remove(old_ghost);
                }
                // If cache is full, REPLACE
                if (t1_size + t2_size >= c_) {
                    victim = replace(/*in_B2=*/false);
                }
            }
        }

        // Insert the new key into T1 (first time seen → recency list)
        DLLNode<K>* node = T1_.pushFront(key);
        T1_map_.insert(key, node);

        return victim;
    }

    /// @brief Warm-register a key during hot-swap — no ghost checks, no eviction.
    ///
    /// Simply adds the key to T1 (as if seen for the first time).
    /// Used when replaying existing cache keys into a fresh ARC policy.
    void onWarmInsert(const K& key) override {
        DLLNode<K>* node = T1_.pushFront(key);
        T1_map_.insert(key, node);
    }

    /// @brief Remove a key from the policy — O(1).
    ///
    /// Searches T1, T2, B1, B2 and removes from whichever list contains it.
    void remove(const K& key) override {
        DLLNode<K>** t1_ptr = T1_map_.tryGet(key);
        if (t1_ptr != nullptr) {
            T1_.remove(*t1_ptr);
            T1_map_.remove(key);
            return;
        }

        DLLNode<K>** t2_ptr = T2_map_.tryGet(key);
        if (t2_ptr != nullptr) {
            T2_.remove(*t2_ptr);
            T2_map_.remove(key);
            return;
        }

        DLLNode<K>** b1_ptr = B1_map_.tryGet(key);
        if (b1_ptr != nullptr) {
            B1_.remove(*b1_ptr);
            B1_map_.remove(key);
            return;
        }

        DLLNode<K>** b2_ptr = B2_map_.tryGet(key);
        if (b2_ptr != nullptr) {
            B2_.remove(*b2_ptr);
            B2_map_.remove(key);
            return;
        }
    }

    // =========================================================================
    // IEvictionPolicy<K> — Metadata
    // =========================================================================

    std::string name() const override { return "ARC"; }

    /// @brief Actual cached entries — only T1 + T2 (ghosts don't count).
    size_t size() const override {
        return T1_.size() + T2_.size();
    }

    size_t capacity() const override { return c_; }

    /// @brief Memory overhead from all 8 internal data structures.
    ///
    /// 4 DLLs (T1,T2,B1,B2): nodes + sentinels
    /// 4 HashMaps: bucket arrays + entries
    size_t memoryOverhead() const override {
        size_t overhead = 0;

        // DLL overhead: each list has (size+2) nodes (including 2 sentinels)
        overhead += (T1_.size() + 2) * sizeof(DLLNode<K>);
        overhead += (T2_.size() + 2) * sizeof(DLLNode<K>);
        overhead += (B1_.size() + 2) * sizeof(DLLNode<K>);
        overhead += (B2_.size() + 2) * sizeof(DLLNode<K>);

        // HashMap overhead: bucket array + entries
        auto mapOverhead = [](const auto& m) -> size_t {
            return m.bucketCount() * sizeof(void*) +
                   m.size() * sizeof(HashEntry<K, DLLNode<K>*>);
        };
        overhead += mapOverhead(T1_map_);
        overhead += mapOverhead(T2_map_);
        overhead += mapOverhead(B1_map_);
        overhead += mapOverhead(B2_map_);

        return overhead;
    }

    // =========================================================================
    // IEvictionPolicy<K> — Hot-swap support
    // =========================================================================

    /// @brief Export all cached keys (T1 + T2) for hot-swap replay.
    ///
    /// Returns keys from both T1 and T2 in LRU→MRU order within each list.
    /// Ghost lists (B1, B2) are NOT exported — they're policy-internal metadata.
    std::vector<K> exportKeys() const override {
        std::vector<K> keys;
        keys.reserve(T1_.size() + T2_.size());

        // T1 keys (LRU→MRU = tail→head, but we iterate head→tail and reverse)
        for (auto* n = T1_.begin(); n != T1_.end(); n = n->next) {
            keys.push_back(n->data);
        }
        // T2 keys
        for (auto* n = T2_.begin(); n != T2_.end(); n = n->next) {
            keys.push_back(n->data);
        }

        return keys;
    }

    /// @brief Clone this policy type with a new capacity.
    std::unique_ptr<IEvictionPolicy<K>> clone(size_t cap) const override {
        return std::make_unique<ARCPolicy<K>>(cap);
    }

    // =========================================================================
    // ARC-specific debug/inspection accessors (useful for testing)
    // =========================================================================

    size_t t1Size() const { return T1_.size(); }
    size_t t2Size() const { return T2_.size(); }
    size_t b1Size() const { return B1_.size(); }
    size_t b2Size() const { return B2_.size(); }
    double getP() const { return p_; }
};

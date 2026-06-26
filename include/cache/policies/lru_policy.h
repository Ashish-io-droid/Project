#pragma once

/// @file lru_policy.h
/// @brief Least Recently Used (LRU) eviction policy — O(1) all operations.
///
/// Data Structures (both from scratch)
/// ====================================
///   • DoublyLinkedList<K> — recency ordering (head = MRU, tail = LRU)
///   • HashMap<K, DLLNode<K>*> — key → DLL node pointer for O(1) lookup
///
/// Memory Layout
/// ==============
///   key_to_node_ (HashMap):
///     "A" → ─────────────────────┐
///     "C" → ─────────────┐       │
///     "B" → ─────┐       │       │
///                ▼       ▼       ▼
///   order_ (DLL):
///     [HEAD] ⟷ [B] ⟷ [C] ⟷ [A] ⟷ [TAIL]
///               MRU              LRU
///
/// Algorithm Summary
/// =================
///   onAccess(key):  O(1) — moveToFront(node)
///   onInsert(key):  O(1) — if full, evict tail; pushFront(key)
///   remove(key):    O(1) — remove from DLL + HashMap
///   eviction:       O(1) — always evicts the tail (least recently used)

#include "cache/eviction_policy.h"
#include "ds/doubly_linked_list.h"
#include "ds/hash_map.h"

#include <algorithm>   // std::reverse
#include <optional>
#include <string>
#include <vector>
#include <memory>

template<typename K>
class LRUPolicy : public IEvictionPolicy<K> {
private:
    size_t capacity_;

    /// Recency list: head = most recently used, tail = least recently used.
    /// On access, the node is moved to the front.
    /// On eviction, the tail node is removed.
    DoublyLinkedList<K> order_;

    /// Maps each key to its DLL node pointer, enabling O(1) lookup + move.
    HashMap<K, DLLNode<K>*> key_to_node_;

public:
    // =========================================================================
    // Construction
    // =========================================================================

    /// @brief Create an LRU policy with the given maximum capacity.
    /// @param cap  Maximum number of keys this policy tracks before evicting.
    explicit LRUPolicy(size_t cap)
        : capacity_(cap), order_(), key_to_node_(cap > 0 ? cap * 2 : 16) {}

    // =========================================================================
    // IEvictionPolicy<K> — Core lifecycle
    // =========================================================================

    /// @brief Mark key as most recently used — O(1).
    ///
    /// Moves the key's node to the front (MRU position) of the recency list.
    /// If the key is already at the front, this is a no-op (optimized in DLL).
    ///
    /// @param key  An existing key that was just accessed.
    void onAccess(const K& key) override {
        DLLNode<K>** node_ptr = key_to_node_.tryGet(key);
        if (node_ptr != nullptr) {
            order_.moveToFront(*node_ptr);
        }
    }

    /// @brief Insert a new key, evicting the LRU key if at capacity — O(1).
    ///
    /// Algorithm:
    ///   1. If size >= capacity: evict the tail node (LRU item)
    ///      a. Get the tail node's key
    ///      b. Remove the tail from the DLL
    ///      c. Remove the key from the HashMap
    ///      d. Store the victim key to return
    ///   2. Push the new key to the front (MRU position)
    ///   3. Map the key to its new node in the HashMap
    ///   4. Return the victim key (or nullopt if no eviction)
    ///
    /// @param key  The new key being inserted.
    /// @return     The evicted LRU key, or std::nullopt if cache wasn't full.
    std::optional<K> onInsert(const K& key) override {
        std::optional<K> victim = std::nullopt;

        // If at capacity, evict the least recently used key (tail of DLL)
        if (order_.size() >= capacity_) {
            DLLNode<K>* lru_node = order_.back();
            K lru_key = lru_node->data;

            // Remove from both data structures
            order_.remove(lru_node);
            key_to_node_.remove(lru_key);

            victim = lru_key;
        }

        // Insert the new key at the MRU position (front of DLL)
        DLLNode<K>* new_node = order_.pushFront(key);
        key_to_node_.insert(key, new_node);

        return victim;
    }

    /// @brief Register a key during hot-swap warm-up — no eviction check.
    ///
    /// Adds the key to the recency list and HashMap without checking capacity.
    /// Used when replaying existing keys into a fresh policy during setPolicy().
    ///
    /// @param key  An existing key to warm-register.
    void onWarmInsert(const K& key) override {
        DLLNode<K>* node = order_.pushFront(key);
        key_to_node_.insert(key, node);
    }

    /// @brief Remove a key from the policy — O(1).
    ///
    /// Called when the user explicitly removes a key from the cache.
    /// Removes the key from both the recency list and the HashMap.
    ///
    /// @param key  The key to remove.
    void remove(const K& key) override {
        DLLNode<K>** node_ptr = key_to_node_.tryGet(key);
        if (node_ptr != nullptr) {
            order_.remove(*node_ptr);
            key_to_node_.remove(key);
        }
    }

    // =========================================================================
    // IEvictionPolicy<K> — Metadata
    // =========================================================================

    /// @brief Returns "LRU".
    std::string name() const override {
        return "LRU";
    }

    /// @brief Compute extra memory used by LRU tracking structures.
    ///
    /// Breakdown:
    ///   DLL nodes:   size * sizeof(DLLNode<K>)          — one per tracked key
    ///   DLL sentinels: 2 * sizeof(DLLNode<K>)           — head + tail
    ///   HashMap buckets: bucketCount * sizeof(void*)     — bucket pointer array
    ///   HashMap entries: size * sizeof(HashEntry<K,V>)   — one per tracked key
    size_t memoryOverhead() const override {
        size_t dll_overhead = (order_.size() + 2) * sizeof(DLLNode<K>);
        size_t map_overhead = key_to_node_.bucketCount() * sizeof(void*)
                            + key_to_node_.size() * sizeof(HashEntry<K, DLLNode<K>*>);
        return dll_overhead + map_overhead;
    }

    /// @brief Number of keys currently tracked.
    size_t size() const override {
        return order_.size();
    }

    /// @brief Maximum capacity.
    size_t capacity() const override {
        return capacity_;
    }

    // =========================================================================
    // IEvictionPolicy<K> — Hot-swap support
    // =========================================================================

    /// @brief Export all tracked keys in insertion order (oldest → newest).
    ///
    /// Walks the DLL from tail to head (LRU → MRU) to produce insertion order.
    /// This is the order in which keys will be replayed into the new policy
    /// during a hot-swap.
    ///
    /// @return Vector of keys, oldest insertion first.
    std::vector<K> exportKeys() const override {
        std::vector<K> keys;
        keys.reserve(order_.size());

        // Walk from tail→head (back→front) for oldest-first order
        // We need to go backwards. Since we only have forward iteration
        // (begin/end), we'll collect forward and reverse.
        for (auto* node = order_.begin(); node != order_.end(); node = node->next) {
            keys.push_back(node->data);
        }

        // Reverse to get oldest-first (tail→head order)
        // Actually, begin() starts at head_->next (MRU), so forward iteration
        // gives us MRU→LRU order. We want LRU→MRU (oldest first), so reverse.
        std::reverse(keys.begin(), keys.end());

        return keys;
    }

    /// @brief Clone this policy type with a new capacity.
    std::unique_ptr<IEvictionPolicy<K>> clone(size_t cap) const override {
        return std::make_unique<LRUPolicy<K>>(cap);
    }
};

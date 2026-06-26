#pragma once

/// @file lfu_policy.h
/// @brief O(1) Least Frequently Used (LFU) eviction policy.
///
/// This is the O(1) LFU design (NOT the naive O(log n) heap approach).
/// Based on the paper by Shah et al. — "An O(1) algorithm for implementing
/// the LFU cache eviction scheme", 2010.
///
/// Data Structures (all from scratch)
/// ====================================
///   • HashMap<K, DLLNode<LFUEntry>*>     — key → DLL node (O(1) lookup)
///   • HashMap<size_t, DoublyLinkedList*>  — frequency → DLL of keys at that freq
///   • size_t min_freq_                   — tracks the current minimum frequency
///
/// Memory Layout
/// ==============
///   min_freq_ = 1
///
///   key_to_node_ (HashMap):
///     "A" → node_ptr in freq=7 bucket
///     "B" → node_ptr in freq=3 bucket
///     "C" → node_ptr in freq=1 bucket
///     "D" → node_ptr in freq=1 bucket
///
///   freq_to_list_ (HashMap):
///     freq=1 → DLL: [HEAD] ⟷ [D,f=1] ⟷ [C,f=1] ⟷ [TAIL]
///                              newest          oldest (evict this!)
///     freq=3 → DLL: [HEAD] ⟷ [B,f=3] ⟷ [TAIL]
///     freq=7 → DLL: [HEAD] ⟷ [A,f=7] ⟷ [TAIL]
///
/// Key Insight: Why min_freq_ Makes Everything O(1)
/// ==================================================
///   We never search for the minimum frequency. min_freq_ is maintained
///   incrementally:
///     • Set to 1 on every onInsert() (new key always has freq 1)
///     • Incremented in onAccess() ONLY when the min-freq bucket empties
///       AND the accessed key was in it
///   This guarantees O(1) eviction — no scanning needed.
///
/// Tie-Breaking
/// =============
///   When multiple keys have the same frequency, the one accessed LEAST
///   RECENTLY (oldest in its frequency bucket) is evicted. Within each
///   bucket, the DLL maintains LRU order: head=newest, tail=oldest.

#include "cache/eviction_policy.h"
#include "ds/doubly_linked_list.h"
#include "ds/hash_map.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// =============================================================================
// LFUEntry — payload stored in each DLL node
// =============================================================================
template<typename K>
struct LFUEntry {
    K key;
    size_t freq;

    LFUEntry() : key(K{}), freq(0) {}
    LFUEntry(const K& k, size_t f) : key(k), freq(f) {}
};

// =============================================================================
// LFUPolicy
// =============================================================================
template<typename K>
class LFUPolicy : public IEvictionPolicy<K> {
private:
    size_t capacity_;

    /// Tracks the smallest frequency across all tracked keys.
    /// Invariant: min_freq_ is always the frequency of the next eviction victim.
    /// Updated on:
    ///   - onInsert(): always set to 1 (new key has freq 1, which is ≤ any existing)
    ///   - onAccess(): incremented when the min-freq bucket empties
    size_t min_freq_;

    /// Key → pointer to DLL node in its frequency bucket.
    /// Enables O(1) lookup of any key's node (for promotion in onAccess).
    HashMap<K, DLLNode<LFUEntry<K>>*> key_to_node_;

    /// Frequency → DLL of keys with that frequency.
    /// Within each DLL: head = most recently accessed, tail = least recently accessed.
    /// DLLs are heap-allocated and owned by this policy (freed in destructor).
    HashMap<size_t, DoublyLinkedList<LFUEntry<K>>*> freq_to_list_;

    // =========================================================================
    // Private helpers
    // =========================================================================

    /// @brief Get or create the DLL for a given frequency.
    DoublyLinkedList<LFUEntry<K>>* getOrCreateBucket(size_t freq) {
        DoublyLinkedList<LFUEntry<K>>** existing = freq_to_list_.tryGet(freq);
        if (existing != nullptr) {
            return *existing;
        }
        auto* new_list = new DoublyLinkedList<LFUEntry<K>>();
        freq_to_list_.insert(freq, new_list);
        return new_list;
    }

    /// @brief Remove a frequency bucket if it's empty, adjusting min_freq_ if needed.
    void cleanupBucketIfEmpty(size_t freq) {
        DoublyLinkedList<LFUEntry<K>>** list_ptr = freq_to_list_.tryGet(freq);
        if (list_ptr != nullptr && (*list_ptr)->empty()) {
            delete *list_ptr;
            freq_to_list_.remove(freq);
            if (freq == min_freq_) {
                // min_freq_ will be corrected:
                //   - In onAccess(): set to new_freq (freq + 1)
                //   - In onInsert(): set to 1
                // We increment here for the onAccess() case
                min_freq_ = freq + 1;
            }
        }
    }

    /// @brief Evict the least frequently used key (tail of min_freq_ bucket).
    ///
    /// When tied on frequency, the oldest entry in that bucket (tail = LRU) is evicted.
    ///
    /// @return The evicted key.
    K evictOne() {
        DoublyLinkedList<LFUEntry<K>>* min_list = freq_to_list_.get(min_freq_);

        // The tail of this list is the LRU among keys with minimum frequency
        DLLNode<LFUEntry<K>>* victim_node = min_list->back();
        K victim_key = victim_node->data.key;

        // Remove from the frequency bucket
        min_list->remove(victim_node);

        // Remove from key→node map
        key_to_node_.remove(victim_key);

        // If the min-freq bucket is now empty, clean it up.
        // Note: min_freq_ will be set to 1 by onInsert() right after eviction,
        // so we don't need to search for the next min here.
        if (min_list->empty()) {
            delete min_list;
            freq_to_list_.remove(min_freq_);
            // min_freq_ left stale — will be reset to 1 in onInsert()
        }

        return victim_key;
    }

public:
    // =========================================================================
    // Construction / Destruction
    // =========================================================================

    explicit LFUPolicy(size_t cap)
        : capacity_(cap),
          min_freq_(0),
          key_to_node_(cap > 0 ? cap * 2 : 16),
          freq_to_list_(16) {}

    /// @brief Destructor — frees all heap-allocated frequency bucket DLLs.
    ~LFUPolicy() {
        freq_to_list_.forEach([](const size_t&, DoublyLinkedList<LFUEntry<K>>* list) {
            delete list;
        });
    }

    // Non-copyable, non-movable (owns heap DLLs via raw pointers)
    LFUPolicy(const LFUPolicy&) = delete;
    LFUPolicy& operator=(const LFUPolicy&) = delete;

    // =========================================================================
    // IEvictionPolicy<K> — Core lifecycle
    // =========================================================================

    /// @brief Promote key to the next frequency bucket — O(1).
    ///
    /// Algorithm:
    ///   1. Look up the key's current node in key_to_node_
    ///   2. old_freq = node->data.freq, new_freq = old_freq + 1
    ///   3. Remove node from old frequency bucket's DLL
    ///   4. If old bucket is now empty AND old_freq == min_freq_ → min_freq_ = new_freq
    ///   5. Insert into new frequency bucket (front = MRU position within bucket)
    ///   6. Update key_to_node_ to point to the new DLL node
    ///
    /// @param key  An existing key that was just accessed.
    void onAccess(const K& key) override {
        DLLNode<LFUEntry<K>>** node_ptr_ptr = key_to_node_.tryGet(key);
        if (node_ptr_ptr == nullptr) return;  // Key not tracked — no-op

        DLLNode<LFUEntry<K>>* old_node = *node_ptr_ptr;
        size_t old_freq = old_node->data.freq;
        size_t new_freq = old_freq + 1;

        // Step 1: Remove from old frequency bucket
        DoublyLinkedList<LFUEntry<K>>* old_list = freq_to_list_.get(old_freq);
        old_list->remove(old_node);  // Deletes the DLL node

        // Step 2: Clean up old bucket if empty, update min_freq_ if needed
        if (old_list->empty()) {
            delete old_list;
            freq_to_list_.remove(old_freq);
            if (old_freq == min_freq_) {
                // The accessed key was the ONLY key at min_freq_.
                // Since we just moved it to old_freq+1, the new minimum is old_freq+1.
                // This is guaranteed correct because:
                //   - All other keys have freq >= old_freq (old_freq was the minimum)
                //   - The only key at old_freq was just moved to old_freq+1
                //   - So the new minimum is old_freq+1 = new_freq
                min_freq_ = new_freq;
            }
        }

        // Step 3: Insert into new frequency bucket (MRU position)
        DoublyLinkedList<LFUEntry<K>>* new_list = getOrCreateBucket(new_freq);
        DLLNode<LFUEntry<K>>* new_node = new_list->pushFront(LFUEntry<K>(key, new_freq));

        // Step 4: Update the key → node mapping
        key_to_node_.insert(key, new_node);  // HashMap::insert updates existing keys
    }

    /// @brief Insert a new key at frequency 1, evicting LFU if at capacity — O(1).
    ///
    /// Algorithm:
    ///   1. If at capacity, evict from min_freq_ bucket (tail = LRU at that freq)
    ///   2. Set min_freq_ = 1 (new key always has the lowest possible frequency)
    ///   3. Insert new key into freq-1 bucket at MRU position
    ///   4. Map key → new node in key_to_node_
    ///
    /// @param key  The new key being inserted.
    /// @return     The evicted key (least frequently used), or nullopt.
    std::optional<K> onInsert(const K& key) override {
        std::optional<K> victim = std::nullopt;

        // If at capacity, evict the least frequently used key
        if (key_to_node_.size() >= capacity_) {
            victim = evictOne();
        }

        // New key starts at frequency 1 — this is always the minimum
        min_freq_ = 1;

        DoublyLinkedList<LFUEntry<K>>* bucket = getOrCreateBucket(1);
        DLLNode<LFUEntry<K>>* node = bucket->pushFront(LFUEntry<K>(key, 1));
        key_to_node_.insert(key, node);

        return victim;
    }

    /// @brief Warm-register a key at frequency 1 without eviction — for hot-swap.
    void onWarmInsert(const K& key) override {
        min_freq_ = 1;
        DoublyLinkedList<LFUEntry<K>>* bucket = getOrCreateBucket(1);
        DLLNode<LFUEntry<K>>* node = bucket->pushFront(LFUEntry<K>(key, 1));
        key_to_node_.insert(key, node);
    }

    /// @brief Remove a key from the policy — O(1).
    void remove(const K& key) override {
        DLLNode<LFUEntry<K>>** node_ptr_ptr = key_to_node_.tryGet(key);
        if (node_ptr_ptr == nullptr) return;

        DLLNode<LFUEntry<K>>* node = *node_ptr_ptr;
        size_t freq = node->data.freq;

        // Remove from the frequency bucket
        DoublyLinkedList<LFUEntry<K>>* list = freq_to_list_.get(freq);
        list->remove(node);

        // Clean up bucket if empty
        if (list->empty()) {
            delete list;
            freq_to_list_.remove(freq);
            // Note: if freq == min_freq_, min_freq_ becomes stale.
            // It will be corrected on the next onInsert() (set to 1)
            // or the next onAccess() of the current min-freq key.
            // We don't search for the next min here — that would break O(1).
        }

        // Remove from key→node map
        key_to_node_.remove(key);
    }

    // =========================================================================
    // IEvictionPolicy<K> — Metadata
    // =========================================================================

    std::string name() const override { return "LFU"; }

    /// @brief Memory overhead from all internal tracking structures.
    ///
    /// Includes: key_to_node_ HashMap overhead + all frequency bucket DLLs +
    /// freq_to_list_ HashMap overhead.
    size_t memoryOverhead() const override {
        size_t overhead = 0;

        // key_to_node_ HashMap: bucket array + entries
        overhead += key_to_node_.bucketCount() * sizeof(void*);
        overhead += key_to_node_.size() * sizeof(HashEntry<K, DLLNode<LFUEntry<K>>*>);

        // freq_to_list_ HashMap: bucket array + entries
        overhead += freq_to_list_.bucketCount() * sizeof(void*);
        // Count varies, but roughly one entry per unique frequency

        // All DLL nodes across all frequency buckets
        freq_to_list_.forEach([&overhead](const size_t&, DoublyLinkedList<LFUEntry<K>>* list) {
            overhead += (list->size() + 2) * sizeof(DLLNode<LFUEntry<K>>);  // +2 for sentinels
        });

        return overhead;
    }

    size_t size() const override { return key_to_node_.size(); }
    size_t capacity() const override { return capacity_; }

    // =========================================================================
    // IEvictionPolicy<K> — Hot-swap support
    // =========================================================================

    /// @brief Export all tracked keys (order: across frequency buckets, oldest first within each).
    std::vector<K> exportKeys() const override {
        std::vector<K> keys;
        keys.reserve(key_to_node_.size());

        // Collect all keys via key_to_node_ forEach
        key_to_node_.forEach([&keys](const K& key, DLLNode<LFUEntry<K>>* const&) {
            keys.push_back(key);
        });

        return keys;
    }

    /// @brief Clone this policy type with a new capacity.
    std::unique_ptr<IEvictionPolicy<K>> clone(size_t cap) const override {
        return std::make_unique<LFUPolicy<K>>(cap);
    }
};

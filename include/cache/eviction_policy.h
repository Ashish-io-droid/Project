#pragma once

/// @file eviction_policy.h
/// @brief Abstract interface for cache eviction policies (Strategy Pattern).
///
/// Design Contract
/// ===============
/// The cache engine holds a pointer to IEvictionPolicy<K> and calls its methods
/// without knowing which concrete policy (LRU, LFU, ARC) is behind it. Policies
/// can be swapped at runtime — the cache engine's code never changes.
///
/// Revised Interface (post-verification)
/// ======================================
/// The original design had a standalone evict() method, but this breaks ARC
/// because ARC's eviction decision depends on the incoming key (ghost list
/// checks for B1/B2). The revised design merges eviction INTO onInsert(),
/// which returns std::optional<K> — the victim key if eviction occurred.
///
/// Method Call Map:
///   Cache::get(key)  → hit   → policy->onAccess(key)
///   Cache::put(key)  → update → policy->onAccess(key)
///   Cache::put(key)  → insert → victim = policy->onInsert(key)
///   Cache::remove(key)        → policy->remove(key)
///   Cache::setPolicy(new_pol) → for key in old->exportKeys():
///                                   new_pol->onWarmInsert(key)

#include <cstddef>     // size_t
#include <memory>      // std::unique_ptr
#include <optional>    // std::optional
#include <string>      // std::string
#include <vector>      // std::vector

template<typename K>
class IEvictionPolicy {
public:
    virtual ~IEvictionPolicy() = default;

    // =========================================================================
    // Core lifecycle methods
    // =========================================================================

    /// @brief Called when an EXISTING key is accessed (cache get hit or put update).
    ///
    /// The policy updates its internal metadata — for example, LRU moves the
    /// key to the MRU position, LFU increments the frequency counter.
    ///
    /// @param key  The key that was accessed.
    virtual void onAccess(const K& key) = 0;

    /// @brief Called when a NEW key is being inserted into the cache.
    ///
    /// The policy:
    ///   1. Checks internal state (ARC: ghost lists B1/B2)
    ///   2. Adapts parameters if needed (ARC: adjusts p)
    ///   3. If at capacity, determines a victim and removes it internally
    ///   4. Registers the new key in its tracking structures
    ///   5. Returns the victim key (if eviction happened), or std::nullopt
    ///
    /// The cache engine uses the returned victim to remove the corresponding
    /// entry from its value storage.
    ///
    /// @param key  The new key being inserted.
    /// @return     The evicted key, or std::nullopt if no eviction was needed.
    virtual std::optional<K> onInsert(const K& key) = 0;

    /// @brief Called during hot-swap warm-up to register a key WITHOUT eviction.
    ///
    /// When the cache swaps policies at runtime, the new policy needs to know
    /// about all existing keys. This method registers a key in the policy's
    /// tracking structures but skips any capacity checks or eviction logic.
    ///
    /// @param key  An existing key to warm-register.
    virtual void onWarmInsert(const K& key) = 0;

    /// @brief Called when a key is explicitly removed by the user (cache.remove()).
    ///
    /// The policy cleans up any internal metadata for this key.
    ///
    /// @param key  The key being removed.
    virtual void remove(const K& key) = 0;

    // =========================================================================
    // Metadata methods
    // =========================================================================

    /// @brief Human-readable policy name (e.g., "LRU", "LFU", "ARC").
    virtual std::string name() const = 0;

    /// @brief Extra memory used by this policy above raw key storage.
    ///
    /// Includes DLL nodes, hash map buckets/entries, ghost entries, etc.
    /// Used by the benchmark runner to compare memory overhead across policies.
    virtual size_t memoryOverhead() const = 0;

    /// @brief Number of keys currently tracked by the policy.
    virtual size_t size() const = 0;

    /// @brief Maximum number of keys this policy can track.
    virtual size_t capacity() const = 0;

    // =========================================================================
    // Hot-swap support
    // =========================================================================

    /// @brief Export all currently tracked keys in insertion order (oldest first).
    ///
    /// Used during hot-swap: the old policy exports its keys, and the new
    /// policy imports them via onWarmInsert() to preserve cache contents.
    ///
    /// @return Vector of keys, ordered from oldest to newest insertion.
    virtual std::vector<K> exportKeys() const = 0;

    /// @brief Create a fresh policy instance with the given capacity.
    ///
    /// Used by the CacheFactory and for cloning during hot-swap.
    ///
    /// @param cap  The capacity for the new policy instance.
    /// @return     A new policy of the same concrete type.
    virtual std::unique_ptr<IEvictionPolicy<K>> clone(size_t cap) const = 0;
};

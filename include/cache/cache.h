#pragma once

#include "eviction_policy.h"
#include "cache_observer.h"

#include <algorithm>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

/**
 * @brief Core cache engine that ties together value storage, an eviction
 *        policy, and observer notifications.
 *
 * @details Design decisions (from verification report):
 *  - Uses `std::mutex` (NOT `std::shared_mutex`) because `onAccess()` mutates
 *    policy state, so even `get()` requires an exclusive lock.
 *  - `put()` delegates eviction to the policy via `onInsert(key)`, which may
 *    return a victim key to evict from storage.
 *  - Hot-swap (`setPolicy()`) replays existing keys with `onWarmInsert()`
 *    (NOT `onInsert()`) to avoid spurious evictions during migration.
 *  - Value storage uses `std::unordered_map<K, V>`.
 *
 * @tparam K  Key type (must be hashable and equality-comparable).
 * @tparam V  Value type (must be copy-assignable).
 */
template<typename K, typename V>
class Cache {
private:
    size_t capacity_;
    std::unordered_map<K, V> storage_;
    std::unique_ptr<IEvictionPolicy<K>> policy_;
    std::vector<ICacheObserver*> observers_;
    mutable std::mutex mutex_;  // Exclusive lock for ALL operations

    // --- Observer notification helpers (called under lock) ---
    void notifyHit(const K& key) {
        std::string k_str = toString(key);
        for (auto* obs : observers_) obs->onHit(k_str);
    }
    void notifyMiss(const K& key) {
        std::string k_str = toString(key);
        for (auto* obs : observers_) obs->onMiss(k_str);
    }
    void notifyEviction(const K& key) {
        std::string k_str = toString(key);
        for (auto* obs : observers_) obs->onEviction(k_str);
    }
    void notifyPolicySwap(const std::string& from, const std::string& to) {
        for (auto* obs : observers_) obs->onPolicySwap(from, to);
    }

    /**
     * @brief Convert a key to its string representation for observer
     *        notifications.
     *
     * Uses a direct return for `std::string` keys and `std::ostringstream`
     * for all other streamable types.
     */
    static std::string toString(const K& key) {
        if constexpr (std::is_same_v<K, std::string>) {
            return key;
        } else {
            std::ostringstream oss;
            oss << key;
            return oss.str();
        }
    }

public:
    /**
     * @brief Construct a Cache with the given capacity and eviction policy.
     *
     * @param capacity  Maximum number of key-value pairs the cache can hold.
     * @param policy    Eviction policy that governs which entries are removed
     *                  when the cache is full.
     */
    Cache(size_t capacity, std::unique_ptr<IEvictionPolicy<K>> policy)
        : capacity_(capacity), policy_(std::move(policy)) {}

    // Delete copy (has mutex and unique_ptr)
    Cache(const Cache&) = delete;
    Cache& operator=(const Cache&) = delete;

    // --- Core API ---

    /**
     * @brief Look up a key in the cache.
     *
     * On HIT:  calls `policy->onAccess()`, notifies observers, returns value.
     * On MISS: notifies observers, returns `std::nullopt`.
     *
     * @param key  The key to look up.
     * @return     The value if present, or `std::nullopt`.
     */
    std::optional<V> get(const K& key) {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = storage_.find(key);
        if (it != storage_.end()) {
            policy_->onAccess(key);
            notifyHit(key);
            return it->second;
        } else {
            notifyMiss(key);
            return std::nullopt;
        }
    }

    /**
     * @brief Insert or update a key-value pair.
     *
     * On UPDATE (key exists): updates the value in-place and calls
     * `onAccess()` to refresh the key's position in the policy.
     *
     * On INSERT (new key): calls `policy->onInsert(key)` which may return
     * a victim key for eviction.  If a victim is returned, it is erased from
     * storage and observers are notified of the eviction.  The new key-value
     * pair is then inserted.
     *
     * @param key    The key to insert or update.
     * @param value  The value to associate with the key.
     */
    void put(const K& key, const V& value) {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = storage_.find(key);
        if (it != storage_.end()) {
            // UPDATE existing key
            it->second = value;
            policy_->onAccess(key);
        } else {
            // INSERT new key — policy handles eviction internally
            auto victim = policy_->onInsert(key);
            if (victim.has_value()) {
                storage_.erase(victim.value());
                notifyEviction(victim.value());
            }
            storage_[key] = value;
        }
    }

    /**
     * @brief Explicitly remove a key from the cache and its eviction policy.
     *
     * @param key  The key to remove.
     * @return     `true` if the key was found and removed, `false` otherwise.
     */
    bool remove(const K& key) {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = storage_.find(key);
        if (it != storage_.end()) {
            storage_.erase(it);
            policy_->remove(key);
            return true;
        }
        return false;
    }

    /**
     * @brief Check if a key exists in the cache without triggering
     *        `onAccess()`.
     *
     * @param key  The key to check.
     * @return     `true` if the key is present.
     */
    bool contains(const K& key) const {
        std::lock_guard<std::mutex> lock(mutex_);
        return storage_.count(key) > 0;
    }

    /**
     * @brief Return the number of entries currently in the cache.
     */
    size_t size() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return storage_.size();
    }

    /**
     * @brief Return the maximum number of entries the cache can hold.
     *
     * Capacity is immutable after construction, so no lock is needed.
     */
    size_t capacity() const {
        return capacity_;  // Immutable, no lock needed
    }

    // --- Hot-Swap ---

    /**
     * @brief Swap the eviction policy at runtime (hot-swap).
     *
     * Exports all tracked keys from the old policy and replays them into
     * the new policy via `onWarmInsert()` — which inserts without triggering
     * eviction — preserving the current cache contents.
     *
     * @param new_policy  The replacement eviction policy.
     */
    void setPolicy(std::unique_ptr<IEvictionPolicy<K>> new_policy) {
        std::lock_guard<std::mutex> lock(mutex_);
        std::string old_name = policy_->name();
        auto keys = policy_->exportKeys();
        for (const auto& key : keys) {
            new_policy->onWarmInsert(key);
        }
        policy_ = std::move(new_policy);
        notifyPolicySwap(old_name, policy_->name());
    }

    // --- Observers ---

    /**
     * @brief Register an observer to receive cache event notifications.
     *
     * The cache does NOT take ownership of the observer pointer.
     *
     * @param observer  Raw pointer to the observer (must outlive the cache
     *                  or be removed before destruction).
     */
    void addObserver(ICacheObserver* observer) {
        std::lock_guard<std::mutex> lock(mutex_);
        observers_.push_back(observer);
    }

    /**
     * @brief Unregister a previously added observer.
     *
     * @param observer  The observer to remove.
     */
    void removeObserver(ICacheObserver* observer) {
        std::lock_guard<std::mutex> lock(mutex_);
        observers_.erase(
            std::remove(observers_.begin(), observers_.end(), observer),
            observers_.end());
    }

    // --- Info ---

    /**
     * @brief Return the name of the currently active eviction policy.
     */
    std::string policyName() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return policy_->name();
    }

    /**
     * @brief Return the estimated memory overhead (in bytes) of the
     *        eviction policy's internal data structures.
     */
    size_t memoryOverhead() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return policy_->memoryOverhead();
    }

    /**
     * @brief Export all keys currently tracked by the eviction policy.
     *
     * Returns keys in policy-specific order (e.g., LRU → tail-to-head).
     * Useful for CLI display and debugging.
     */
    std::vector<K> exportKeys() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return policy_->exportKeys();
    }
};

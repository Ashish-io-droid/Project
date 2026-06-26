#pragma once

#include <string>

/// @brief Observer interface for cache events (Observer Pattern).
///
/// Implementations receive callbacks for every cache operation:
/// hits, misses, evictions, and policy swaps. This decouples
/// metrics collection from cache logic.
class ICacheObserver {
public:
    virtual ~ICacheObserver() = default;

    /// @brief Called on every cache hit.
    /// @param key  String representation of the key that was found.
    virtual void onHit(const std::string& key) = 0;

    /// @brief Called on every cache miss.
    /// @param key  String representation of the key that was not found.
    virtual void onMiss(const std::string& key) = 0;

    /// @brief Called when an entry is evicted by the eviction policy.
    /// @param key  String representation of the evicted key.
    virtual void onEviction(const std::string& key) = 0;

    /// @brief Called when the eviction policy is hot-swapped.
    /// @param from  Name of the old policy (e.g., "LRU").
    /// @param to    Name of the new policy (e.g., "ARC").
    virtual void onPolicySwap(const std::string& from, const std::string& to) = 0;
};

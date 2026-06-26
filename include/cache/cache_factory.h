#pragma once

#include "cache.h"
#include "policies/lru_policy.h"
#include "policies/lfu_policy.h"
#include "policies/arc_policy.h"

#include <memory>
#include <stdexcept>
#include <string>

/**
 * @brief Supported eviction policy types.
 */
enum class PolicyType { LRU, LFU, ARC };

/**
 * @brief Factory for creating Cache instances with specific eviction policies.
 *
 * Provides convenience methods for:
 *  - Creating a fully configured `Cache<K, V>` with a chosen policy.
 *  - Creating a standalone `IEvictionPolicy<K>` (useful for hot-swap).
 *  - Converting between `PolicyType` enum and string representations.
 */
class CacheFactory {
public:
    /**
     * @brief Create a Cache with the specified eviction policy.
     *
     * @tparam K         Key type.
     * @tparam V         Value type.
     * @param  type      The eviction policy to use.
     * @param  capacity  Maximum number of entries in the cache.
     * @return           A `unique_ptr` to the newly created cache.
     */
    template<typename K, typename V>
    static std::unique_ptr<Cache<K, V>> create(
        PolicyType type, size_t capacity) {
        auto policy = createPolicy<K>(type, capacity);
        return std::make_unique<Cache<K, V>>(capacity, std::move(policy));
    }

    /**
     * @brief Create a standalone eviction policy instance.
     *
     * Useful for hot-swap scenarios where you want to construct a new
     * policy and pass it to `Cache::setPolicy()`.
     *
     * @tparam K         Key type.
     * @param  type      The eviction policy to create.
     * @param  capacity  Maximum number of entries the policy should track.
     * @return           A `unique_ptr` to the newly created policy.
     */
    template<typename K>
    static std::unique_ptr<IEvictionPolicy<K>> createPolicy(
        PolicyType type, size_t capacity) {
        switch (type) {
            case PolicyType::LRU: return std::make_unique<LRUPolicy<K>>(capacity);
            case PolicyType::LFU: return std::make_unique<LFUPolicy<K>>(capacity);
            case PolicyType::ARC: return std::make_unique<ARCPolicy<K>>(capacity);
            default: throw std::invalid_argument("Unknown policy type");
        }
    }

    /**
     * @brief Convert a PolicyType enum value to its string representation.
     *
     * @param type  The policy type.
     * @return      A human-readable name (e.g. "LRU", "LFU", "ARC").
     */
    static std::string policyName(PolicyType type) {
        switch (type) {
            case PolicyType::LRU: return "LRU";
            case PolicyType::LFU: return "LFU";
            case PolicyType::ARC: return "ARC";
            default: return "Unknown";
        }
    }

    /**
     * @brief Parse a string into a PolicyType enum value.
     *
     * Accepts both uppercase and lowercase forms (e.g. "LRU" or "lru").
     *
     * @param  name  The policy name string.
     * @return       The corresponding PolicyType.
     * @throws std::invalid_argument  If the name is not recognized.
     */
    static PolicyType fromString(const std::string& name) {
        if (name == "LRU" || name == "lru") return PolicyType::LRU;
        if (name == "LFU" || name == "lfu") return PolicyType::LFU;
        if (name == "ARC" || name == "arc") return PolicyType::ARC;
        throw std::invalid_argument("Unknown policy name: " + name);
    }
};

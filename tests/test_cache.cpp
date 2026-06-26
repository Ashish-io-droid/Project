/// @file test_cache.cpp
/// @brief Comprehensive unit tests for the Cache engine — verifies get/put/remove,
///        eviction delegation to policies, observer notification, and factory creation.

#include "cache/cache.h"
#include "cache/cache_factory.h"
#include "cache/telemetry_collector.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <iostream>
#include <optional>
#include <string>
#include <vector>

// =============================================================================
// Minimal test framework
// =============================================================================
#define TEST(name) void name()
#define RUN_TEST(name) do { \
    std::cout << "Running " << #name << "... "; \
    name(); \
    std::cout << "PASSED" << std::endl; \
} while(0)

#define ASSERT_EQ(a, b) do { \
    auto _a = (a); auto _b = (b); \
    if (_a != _b) { \
        std::cerr << "\n  ASSERT_EQ FAILED at " << __FILE__ << ":" << __LINE__ \
                  << "\n  Expected: " << _b << "\n  Actual:   " << _a << std::endl; \
        assert(false); \
    } \
} while(0)

#define ASSERT_TRUE(x)  assert(x)
#define ASSERT_FALSE(x) assert(!(x))

#define ASSERT_NEAR(a, b, eps) do { \
    double _a = (a); double _b = (b); \
    if (std::fabs(_a - _b) > (eps)) { \
        std::cerr << "\n  ASSERT_NEAR FAILED at " << __FILE__ << ":" << __LINE__ \
                  << "\n  Expected: " << _b << " ± " << (eps) \
                  << "\n  Actual:   " << _a << std::endl; \
        assert(false); \
    } \
} while(0)

// =============================================================================
// Test: Create cache via factory (LRU)
// =============================================================================
TEST(TestFactoryCreateLRU) {
    auto cache = CacheFactory::create<std::string, int>(PolicyType::LRU, 3);
    ASSERT_EQ(cache->policyName(), std::string("LRU"));
    ASSERT_EQ(cache->size(), 0u);
    ASSERT_EQ(cache->capacity(), 3u);
}

// =============================================================================
// Test: Create cache via factory (LFU)
// =============================================================================
TEST(TestFactoryCreateLFU) {
    auto cache = CacheFactory::create<std::string, int>(PolicyType::LFU, 5);
    ASSERT_EQ(cache->policyName(), std::string("LFU"));
    ASSERT_EQ(cache->capacity(), 5u);
}

// =============================================================================
// Test: Create cache via factory (ARC)
// =============================================================================
TEST(TestFactoryCreateARC) {
    auto cache = CacheFactory::create<std::string, int>(PolicyType::ARC, 10);
    ASSERT_EQ(cache->policyName(), std::string("ARC"));
}

// =============================================================================
// Test: Basic put and get
// =============================================================================
TEST(TestPutGet) {
    auto cache = CacheFactory::create<std::string, int>(PolicyType::LRU, 5);

    cache->put("hello", 42);
    auto val = cache->get("hello");
    ASSERT_TRUE(val.has_value());
    ASSERT_EQ(val.value(), 42);
}

// =============================================================================
// Test: Get miss returns nullopt
// =============================================================================
TEST(TestGetMiss) {
    auto cache = CacheFactory::create<std::string, int>(PolicyType::LRU, 5);
    auto val = cache->get("nonexistent");
    ASSERT_FALSE(val.has_value());
}

// =============================================================================
// Test: Put update overwrites value
// =============================================================================
TEST(TestPutUpdate) {
    auto cache = CacheFactory::create<std::string, int>(PolicyType::LRU, 5);

    cache->put("key", 1);
    cache->put("key", 99);

    ASSERT_EQ(cache->size(), 1u);  // No duplicate
    ASSERT_EQ(cache->get("key").value(), 99);  // Updated
}

// =============================================================================
// Test: Remove existing key
// =============================================================================
TEST(TestRemove) {
    auto cache = CacheFactory::create<std::string, int>(PolicyType::LRU, 5);
    cache->put("A", 1);
    cache->put("B", 2);

    bool removed = cache->remove("A");
    ASSERT_TRUE(removed);
    ASSERT_EQ(cache->size(), 1u);
    ASSERT_FALSE(cache->get("A").has_value());
    ASSERT_TRUE(cache->get("B").has_value());
}

// =============================================================================
// Test: Remove non-existent key
// =============================================================================
TEST(TestRemoveNonExistent) {
    auto cache = CacheFactory::create<std::string, int>(PolicyType::LRU, 5);
    cache->put("A", 1);
    bool removed = cache->remove("Z");
    ASSERT_FALSE(removed);
    ASSERT_EQ(cache->size(), 1u);
}

// =============================================================================
// Test: Contains
// =============================================================================
TEST(TestContains) {
    auto cache = CacheFactory::create<std::string, int>(PolicyType::LRU, 5);
    cache->put("A", 1);

    ASSERT_TRUE(cache->contains("A"));
    ASSERT_FALSE(cache->contains("B"));
}

// =============================================================================
// Test: LRU eviction through cache engine
// =============================================================================
TEST(TestLRUEviction) {
    auto cache = CacheFactory::create<std::string, int>(PolicyType::LRU, 3);

    cache->put("A", 1);
    cache->put("B", 2);
    cache->put("C", 3);

    // Access A to make it MRU
    cache->get("A");

    // Insert D — should evict B (LRU)
    cache->put("D", 4);

    ASSERT_EQ(cache->size(), 3u);
    ASSERT_FALSE(cache->get("B").has_value());  // B evicted
    ASSERT_TRUE(cache->get("A").has_value());   // A survived (was accessed)
    ASSERT_TRUE(cache->get("C").has_value());   // C survived
    ASSERT_TRUE(cache->get("D").has_value());   // D is new
}

// =============================================================================
// Test: LFU eviction through cache engine
// =============================================================================
TEST(TestLFUEviction) {
    auto cache = CacheFactory::create<std::string, int>(PolicyType::LFU, 3);

    cache->put("A", 1);
    cache->put("B", 2);
    cache->put("C", 3);

    // Access A and B (increase frequency)
    cache->get("A");  // A:freq=2
    cache->get("B");  // B:freq=2
    // C remains at freq=1

    // Insert D — should evict C (lowest frequency)
    cache->put("D", 4);

    ASSERT_EQ(cache->size(), 3u);
    ASSERT_FALSE(cache->get("C").has_value());  // C evicted (lowest freq)
    ASSERT_TRUE(cache->get("A").has_value());   // A survived
    ASSERT_TRUE(cache->get("B").has_value());   // B survived
}

// =============================================================================
// Test: ARC eviction through cache engine
// =============================================================================
TEST(TestARCEviction) {
    auto cache = CacheFactory::create<std::string, int>(PolicyType::ARC, 3);

    cache->put("A", 1);
    cache->put("B", 2);
    cache->put("C", 3);

    // Access A to promote to T2
    cache->get("A");

    // Insert D — should evict from T1 (p=0, |T1| > p)
    cache->put("D", 4);

    ASSERT_EQ(cache->size(), 3u);
    ASSERT_TRUE(cache->get("A").has_value());   // A in T2, survives
}

// =============================================================================
// Test: Observer — TelemetryCollector counts hits and misses
// =============================================================================
TEST(TestTelemetryHitsMisses) {
    auto cache = CacheFactory::create<std::string, int>(PolicyType::LRU, 5);
    TelemetryCollector telemetry;
    cache->addObserver(&telemetry);

    cache->put("A", 1);
    cache->put("B", 2);

    cache->get("A");  // hit
    cache->get("B");  // hit
    cache->get("C");  // miss
    cache->get("D");  // miss

    ASSERT_EQ(telemetry.totalHits(), 2u);
    ASSERT_EQ(telemetry.totalMisses(), 2u);
    ASSERT_NEAR(telemetry.cumulativeHitRate(), 0.5, 0.001);
}

// =============================================================================
// Test: Observer — eviction count
// =============================================================================
TEST(TestTelemetryEvictions) {
    auto cache = CacheFactory::create<std::string, int>(PolicyType::LRU, 2);
    TelemetryCollector telemetry;
    cache->addObserver(&telemetry);

    cache->put("A", 1);
    cache->put("B", 2);
    cache->put("C", 3);  // evicts A
    cache->put("D", 4);  // evicts B

    ASSERT_EQ(telemetry.evictionCount(), 2u);
}

// =============================================================================
// Test: Observer — remove observer stops notifications
// =============================================================================
TEST(TestRemoveObserver) {
    auto cache = CacheFactory::create<std::string, int>(PolicyType::LRU, 5);
    TelemetryCollector telemetry;
    cache->addObserver(&telemetry);

    cache->get("A");  // miss
    ASSERT_EQ(telemetry.totalMisses(), 1u);

    cache->removeObserver(&telemetry);
    cache->get("B");  // miss — but observer removed

    ASSERT_EQ(telemetry.totalMisses(), 1u);  // Should not increase
}

// =============================================================================
// Test: Rolling hit rate
// =============================================================================
TEST(TestRollingHitRate) {
    auto cache = CacheFactory::create<std::string, int>(PolicyType::LRU, 100);
    TelemetryCollector telemetry;
    cache->addObserver(&telemetry);

    // Insert 10 keys
    for (int i = 0; i < 10; ++i) {
        cache->put(std::to_string(i), i);
    }

    // 10 hits
    for (int i = 0; i < 10; ++i) {
        cache->get(std::to_string(i));
    }

    // 10 misses
    for (int i = 100; i < 110; ++i) {
        cache->get(std::to_string(i));
    }

    // Rolling rate: 10 hits out of 20 ops = 50%
    ASSERT_NEAR(telemetry.rollingHitRate(), 0.5, 0.01);
}

// =============================================================================
// Test: Telemetry reset
// =============================================================================
TEST(TestTelemetryReset) {
    auto cache = CacheFactory::create<std::string, int>(PolicyType::LRU, 5);
    TelemetryCollector telemetry;
    cache->addObserver(&telemetry);

    cache->put("A", 1);
    cache->get("A");  // hit
    cache->get("B");  // miss

    telemetry.reset();

    ASSERT_EQ(telemetry.totalHits(), 0u);
    ASSERT_EQ(telemetry.totalMisses(), 0u);
    ASSERT_EQ(telemetry.evictionCount(), 0u);
}

// =============================================================================
// Test: Telemetry CSV export
// =============================================================================
TEST(TestTelemetryCSV) {
    TelemetryCollector telemetry;
    // The CSV string should contain something — not testing exact format
    std::string csv = telemetry.toCSV("LRU", 100);
    ASSERT_TRUE(csv.size() > 0);
    ASSERT_TRUE(csv.find("LRU") != std::string::npos);
}

// =============================================================================
// Test: Factory policy name conversion
// =============================================================================
TEST(TestFactoryPolicyName) {
    ASSERT_EQ(CacheFactory::policyName(PolicyType::LRU), std::string("LRU"));
    ASSERT_EQ(CacheFactory::policyName(PolicyType::LFU), std::string("LFU"));
    ASSERT_EQ(CacheFactory::policyName(PolicyType::ARC), std::string("ARC"));
}

// =============================================================================
// Test: Factory fromString conversion
// =============================================================================
TEST(TestFactoryFromString) {
    ASSERT_TRUE(CacheFactory::fromString("LRU") == PolicyType::LRU);
    ASSERT_TRUE(CacheFactory::fromString("lfu") == PolicyType::LFU);
    ASSERT_TRUE(CacheFactory::fromString("ARC") == PolicyType::ARC);
}

// =============================================================================
// Test: Integer key cache
// =============================================================================
TEST(TestIntegerKeyCache) {
    auto cache = CacheFactory::create<int, std::string>(PolicyType::LRU, 3);

    cache->put(1, "one");
    cache->put(2, "two");
    cache->put(3, "three");

    ASSERT_EQ(cache->get(1).value(), std::string("one"));
    ASSERT_EQ(cache->get(2).value(), std::string("two"));
    ASSERT_EQ(cache->get(3).value(), std::string("three"));
}

// =============================================================================
// Test: Memory overhead is reported
// =============================================================================
TEST(TestMemoryOverhead) {
    auto cache = CacheFactory::create<std::string, int>(PolicyType::LRU, 100);
    size_t overhead = cache->memoryOverhead();
    ASSERT_TRUE(overhead > 0);

    cache->put("A", 1);
    cache->put("B", 2);
    size_t loaded = cache->memoryOverhead();
    ASSERT_TRUE(loaded > overhead);
}

// =============================================================================
// Test: Large-scale correctness
// =============================================================================
TEST(TestLargeScale) {
    auto cache = CacheFactory::create<int, int>(PolicyType::LRU, 500);
    TelemetryCollector telemetry;
    cache->addObserver(&telemetry);

    // Insert 1000 keys into cache of size 500
    for (int i = 0; i < 1000; ++i) {
        cache->put(i, i * 10);
    }
    ASSERT_EQ(cache->size(), 500u);

    // Only keys 500-999 should remain (LRU evicted 0-499)
    for (int i = 0; i < 500; ++i) {
        ASSERT_FALSE(cache->get(i).has_value());
    }
    for (int i = 500; i < 1000; ++i) {
        auto val = cache->get(i);
        ASSERT_TRUE(val.has_value());
        ASSERT_EQ(val.value(), i * 10);
    }

    ASSERT_EQ(telemetry.evictionCount(), 500u);
}

// =============================================================================
// Test: Mixed operations on all three policies
// =============================================================================
TEST(TestAllPoliciesMixedOps) {
    for (auto policy_type : {PolicyType::LRU, PolicyType::LFU, PolicyType::ARC}) {
        auto cache = CacheFactory::create<std::string, int>(policy_type, 5);

        // Insert 5 keys
        cache->put("A", 1);
        cache->put("B", 2);
        cache->put("C", 3);
        cache->put("D", 4);
        cache->put("E", 5);
        ASSERT_EQ(cache->size(), 5u);

        // Get existing
        ASSERT_EQ(cache->get("C").value(), 3);

        // Update existing
        cache->put("A", 100);
        ASSERT_EQ(cache->get("A").value(), 100);
        ASSERT_EQ(cache->size(), 5u);  // No growth

        // Remove
        cache->remove("B");
        ASSERT_EQ(cache->size(), 4u);
        ASSERT_FALSE(cache->contains("B"));

        // Insert triggers eviction (back to 5)
        cache->put("F", 6);
        cache->put("G", 7);
        ASSERT_EQ(cache->size(), 5u);
    }
}

// =============================================================================
// Main
// =============================================================================
int main() {
    std::cout << "=== Cache Engine Test Suite ===" << std::endl;

    RUN_TEST(TestFactoryCreateLRU);
    RUN_TEST(TestFactoryCreateLFU);
    RUN_TEST(TestFactoryCreateARC);
    RUN_TEST(TestPutGet);
    RUN_TEST(TestGetMiss);
    RUN_TEST(TestPutUpdate);
    RUN_TEST(TestRemove);
    RUN_TEST(TestRemoveNonExistent);
    RUN_TEST(TestContains);
    RUN_TEST(TestLRUEviction);
    RUN_TEST(TestLFUEviction);
    RUN_TEST(TestARCEviction);
    RUN_TEST(TestTelemetryHitsMisses);
    RUN_TEST(TestTelemetryEvictions);
    RUN_TEST(TestRemoveObserver);
    RUN_TEST(TestRollingHitRate);
    RUN_TEST(TestTelemetryReset);
    RUN_TEST(TestTelemetryCSV);
    RUN_TEST(TestFactoryPolicyName);
    RUN_TEST(TestFactoryFromString);
    RUN_TEST(TestIntegerKeyCache);
    RUN_TEST(TestMemoryOverhead);
    RUN_TEST(TestLargeScale);
    RUN_TEST(TestAllPoliciesMixedOps);

    std::cout << "\n=== All 24 tests PASSED ===" << std::endl;
    return 0;
}

/// @file test_hot_swap.cpp
/// @brief Comprehensive unit tests for hot-swapping eviction policies at runtime.
///
/// Verifies that:
///   - Data is preserved across policy swaps
///   - onWarmInsert() is used (not onInsert) to avoid spurious eviction
///   - All 6 swap permutations work (LRU↔LFU↔ARC)
///   - Telemetry records swaps
///   - Cache continues to function normally after swap

#include "cache/cache.h"
#include "cache/cache_factory.h"
#include "cache/telemetry_collector.h"

#include <cassert>
#include <cmath>
#include <iostream>
#include <set>
#include <string>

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

// =============================================================================
// Test: LRU → LFU swap preserves all data
// =============================================================================
TEST(TestSwapLRUtoLFU) {
    auto cache = CacheFactory::create<std::string, int>(PolicyType::LRU, 5);

    cache->put("A", 1);
    cache->put("B", 2);
    cache->put("C", 3);
    cache->put("D", 4);
    cache->put("E", 5);

    // Swap to LFU
    cache->setPolicy(CacheFactory::createPolicy<std::string>(PolicyType::LFU, 5));

    ASSERT_EQ(cache->policyName(), std::string("LFU"));
    ASSERT_EQ(cache->size(), 5u);

    // All data preserved
    ASSERT_EQ(cache->get("A").value(), 1);
    ASSERT_EQ(cache->get("B").value(), 2);
    ASSERT_EQ(cache->get("C").value(), 3);
    ASSERT_EQ(cache->get("D").value(), 4);
    ASSERT_EQ(cache->get("E").value(), 5);
}

// =============================================================================
// Test: LFU → ARC swap preserves all data
// =============================================================================
TEST(TestSwapLFUtoARC) {
    auto cache = CacheFactory::create<std::string, int>(PolicyType::LFU, 5);

    cache->put("X", 10);
    cache->put("Y", 20);
    cache->put("Z", 30);

    cache->setPolicy(CacheFactory::createPolicy<std::string>(PolicyType::ARC, 5));

    ASSERT_EQ(cache->policyName(), std::string("ARC"));
    ASSERT_EQ(cache->size(), 3u);
    ASSERT_EQ(cache->get("X").value(), 10);
    ASSERT_EQ(cache->get("Y").value(), 20);
    ASSERT_EQ(cache->get("Z").value(), 30);
}

// =============================================================================
// Test: ARC → LRU swap preserves all data
// =============================================================================
TEST(TestSwapARCtoLRU) {
    auto cache = CacheFactory::create<std::string, int>(PolicyType::ARC, 4);

    cache->put("one", 1);
    cache->put("two", 2);
    cache->put("three", 3);
    cache->put("four", 4);

    cache->setPolicy(CacheFactory::createPolicy<std::string>(PolicyType::LRU, 4));

    ASSERT_EQ(cache->policyName(), std::string("LRU"));
    ASSERT_EQ(cache->size(), 4u);
    ASSERT_EQ(cache->get("one").value(), 1);
    ASSERT_EQ(cache->get("two").value(), 2);
    ASSERT_EQ(cache->get("three").value(), 3);
    ASSERT_EQ(cache->get("four").value(), 4);
}

// =============================================================================
// Test: LRU → ARC swap
// =============================================================================
TEST(TestSwapLRUtoARC) {
    auto cache = CacheFactory::create<std::string, int>(PolicyType::LRU, 3);

    cache->put("A", 1);
    cache->put("B", 2);
    cache->put("C", 3);

    cache->setPolicy(CacheFactory::createPolicy<std::string>(PolicyType::ARC, 3));

    ASSERT_EQ(cache->policyName(), std::string("ARC"));
    ASSERT_EQ(cache->size(), 3u);
    ASSERT_TRUE(cache->get("A").has_value());
    ASSERT_TRUE(cache->get("B").has_value());
    ASSERT_TRUE(cache->get("C").has_value());
}

// =============================================================================
// Test: LFU → LRU swap
// =============================================================================
TEST(TestSwapLFUtoLRU) {
    auto cache = CacheFactory::create<std::string, int>(PolicyType::LFU, 3);

    cache->put("A", 1);
    cache->put("B", 2);
    cache->put("C", 3);

    cache->setPolicy(CacheFactory::createPolicy<std::string>(PolicyType::LRU, 3));

    ASSERT_EQ(cache->policyName(), std::string("LRU"));
    ASSERT_EQ(cache->size(), 3u);
}

// =============================================================================
// Test: ARC → LFU swap
// =============================================================================
TEST(TestSwapARCtoLFU) {
    auto cache = CacheFactory::create<std::string, int>(PolicyType::ARC, 3);

    cache->put("A", 1);
    cache->put("B", 2);
    cache->put("C", 3);

    cache->setPolicy(CacheFactory::createPolicy<std::string>(PolicyType::LFU, 3));

    ASSERT_EQ(cache->policyName(), std::string("LFU"));
    ASSERT_EQ(cache->size(), 3u);
}

// =============================================================================
// Test: Swap with full cache — no data loss
// =============================================================================
TEST(TestSwapAtFullCapacity) {
    auto cache = CacheFactory::create<int, int>(PolicyType::LRU, 100);

    // Fill completely
    for (int i = 0; i < 100; ++i) {
        cache->put(i, i * 10);
    }
    ASSERT_EQ(cache->size(), 100u);

    // Swap to LFU
    cache->setPolicy(CacheFactory::createPolicy<int>(PolicyType::LFU, 100));

    ASSERT_EQ(cache->size(), 100u);

    // All data preserved
    for (int i = 0; i < 100; ++i) {
        auto val = cache->get(i);
        ASSERT_TRUE(val.has_value());
        ASSERT_EQ(val.value(), i * 10);
    }
}

// =============================================================================
// Test: Eviction works correctly after swap
// =============================================================================
TEST(TestEvictionAfterSwap) {
    auto cache = CacheFactory::create<std::string, int>(PolicyType::LRU, 3);

    cache->put("A", 1);
    cache->put("B", 2);
    cache->put("C", 3);

    // Swap to LFU
    cache->setPolicy(CacheFactory::createPolicy<std::string>(PolicyType::LFU, 3));

    // Access A and B to boost frequency
    cache->get("A");
    cache->get("B");

    // Insert D — should evict C (lowest frequency in LFU)
    cache->put("D", 4);

    ASSERT_FALSE(cache->get("C").has_value());
    ASSERT_TRUE(cache->get("A").has_value());
    ASSERT_TRUE(cache->get("B").has_value());
    ASSERT_TRUE(cache->get("D").has_value());
}

// =============================================================================
// Test: Multiple swaps in sequence
// =============================================================================
TEST(TestMultipleSwaps) {
    auto cache = CacheFactory::create<std::string, int>(PolicyType::LRU, 5);

    cache->put("A", 1);
    cache->put("B", 2);
    cache->put("C", 3);

    // LRU → LFU
    cache->setPolicy(CacheFactory::createPolicy<std::string>(PolicyType::LFU, 5));
    ASSERT_EQ(cache->policyName(), std::string("LFU"));
    ASSERT_EQ(cache->size(), 3u);

    cache->put("D", 4);

    // LFU → ARC
    cache->setPolicy(CacheFactory::createPolicy<std::string>(PolicyType::ARC, 5));
    ASSERT_EQ(cache->policyName(), std::string("ARC"));
    ASSERT_EQ(cache->size(), 4u);

    cache->put("E", 5);

    // ARC → LRU
    cache->setPolicy(CacheFactory::createPolicy<std::string>(PolicyType::LRU, 5));
    ASSERT_EQ(cache->policyName(), std::string("LRU"));
    ASSERT_EQ(cache->size(), 5u);

    // All 5 keys present
    ASSERT_TRUE(cache->get("A").has_value());
    ASSERT_TRUE(cache->get("B").has_value());
    ASSERT_TRUE(cache->get("C").has_value());
    ASSERT_TRUE(cache->get("D").has_value());
    ASSERT_TRUE(cache->get("E").has_value());
}

// =============================================================================
// Test: Observer records swap events
// =============================================================================
TEST(TestSwapNotifiesObserver) {
    auto cache = CacheFactory::create<std::string, int>(PolicyType::LRU, 5);
    TelemetryCollector telemetry;
    cache->addObserver(&telemetry);

    cache->setPolicy(CacheFactory::createPolicy<std::string>(PolicyType::LFU, 5));
    ASSERT_EQ(telemetry.swapCount(), 1u);

    cache->setPolicy(CacheFactory::createPolicy<std::string>(PolicyType::ARC, 5));
    ASSERT_EQ(telemetry.swapCount(), 2u);
}

// =============================================================================
// Test: Swap with empty cache
// =============================================================================
TEST(TestSwapEmptyCache) {
    auto cache = CacheFactory::create<std::string, int>(PolicyType::LRU, 5);

    // Swap with nothing in cache
    cache->setPolicy(CacheFactory::createPolicy<std::string>(PolicyType::ARC, 5));

    ASSERT_EQ(cache->policyName(), std::string("ARC"));
    ASSERT_EQ(cache->size(), 0u);

    // Normal operations work
    cache->put("X", 42);
    ASSERT_EQ(cache->get("X").value(), 42);
}

// =============================================================================
// Test: Swap preserves correct values (not just keys)
// =============================================================================
TEST(TestSwapPreservesValues) {
    auto cache = CacheFactory::create<std::string, std::string>(PolicyType::LRU, 3);

    cache->put("name", "Alice");
    cache->put("city", "Wonderland");
    cache->put("pet", "Cheshire Cat");

    cache->setPolicy(CacheFactory::createPolicy<std::string>(PolicyType::ARC, 3));

    ASSERT_EQ(cache->get("name").value(), std::string("Alice"));
    ASSERT_EQ(cache->get("city").value(), std::string("Wonderland"));
    ASSERT_EQ(cache->get("pet").value(), std::string("Cheshire Cat"));
}

// =============================================================================
// Test: Swap to same policy type
// =============================================================================
TEST(TestSwapToSamePolicy) {
    auto cache = CacheFactory::create<std::string, int>(PolicyType::LRU, 3);

    cache->put("A", 1);
    cache->put("B", 2);

    // Swap LRU → LRU (fresh LRU)
    cache->setPolicy(CacheFactory::createPolicy<std::string>(PolicyType::LRU, 3));

    ASSERT_EQ(cache->policyName(), std::string("LRU"));
    ASSERT_EQ(cache->size(), 2u);
    ASSERT_EQ(cache->get("A").value(), 1);
    ASSERT_EQ(cache->get("B").value(), 2);
}

// =============================================================================
// Main
// =============================================================================
int main() {
    std::cout << "=== Hot-Swap Test Suite ===" << std::endl;

    RUN_TEST(TestSwapLRUtoLFU);
    RUN_TEST(TestSwapLFUtoARC);
    RUN_TEST(TestSwapARCtoLRU);
    RUN_TEST(TestSwapLRUtoARC);
    RUN_TEST(TestSwapLFUtoLRU);
    RUN_TEST(TestSwapARCtoLFU);
    RUN_TEST(TestSwapAtFullCapacity);
    RUN_TEST(TestEvictionAfterSwap);
    RUN_TEST(TestMultipleSwaps);
    RUN_TEST(TestSwapNotifiesObserver);
    RUN_TEST(TestSwapEmptyCache);
    RUN_TEST(TestSwapPreservesValues);
    RUN_TEST(TestSwapToSamePolicy);

    std::cout << "\n=== All 13 tests PASSED ===" << std::endl;
    return 0;
}

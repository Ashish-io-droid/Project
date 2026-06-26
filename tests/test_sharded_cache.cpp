/// @file test_sharded_cache.cpp
/// @brief Comprehensive unit tests for ShardedCache — verifies shard routing,
///        capacity distribution, eviction per-shard, hot-swap across shards,
///        observer propagation, multi-threaded correctness, and edge cases.

#include "cache/sharded_cache.h"
#include "cache/cache_factory.h"
#include "cache/telemetry_collector.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <iostream>
#include <mutex>
#include <set>
#include <string>
#include <thread>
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

// Helper: create a sharded LRU cache
template<typename K, typename V>
std::unique_ptr<ShardedCache<K, V>> makeLRU(size_t total_cap, size_t shards) {
    return std::make_unique<ShardedCache<K, V>>(total_cap, shards,
        [](size_t cap) { return std::make_unique<LRUPolicy<K>>(cap); });
}

// =============================================================================
// Test: Basic construction
// =============================================================================
TEST(TestConstruction) {
    auto sc = makeLRU<std::string, int>(12, 4);
    ASSERT_EQ(sc->size(), 0u);
    ASSERT_EQ(sc->totalCapacity(), 12u);
    ASSERT_EQ(sc->numShards(), 4u);
    ASSERT_EQ(sc->policyName(), std::string("LRU"));
}

// =============================================================================
// Test: Even capacity distribution
// =============================================================================
TEST(TestEvenCapacity) {
    auto sc = makeLRU<std::string, int>(12, 4);
    // 12 / 4 = 3 each, no remainder
    for (size_t i = 0; i < 4; ++i) {
        ASSERT_EQ(sc->shardCapacity(i), 3u);
    }
}

// =============================================================================
// Test: Uneven capacity distribution (remainder goes to first shards)
// =============================================================================
TEST(TestUnevenCapacity) {
    auto sc = makeLRU<std::string, int>(10, 3);
    // 10 / 3 = 3 base, remainder = 1
    // shard[0] = 4, shard[1] = 3, shard[2] = 3
    ASSERT_EQ(sc->shardCapacity(0), 4u);
    ASSERT_EQ(sc->shardCapacity(1), 3u);
    ASSERT_EQ(sc->shardCapacity(2), 3u);
}

// =============================================================================
// Test: Basic put and get
// =============================================================================
TEST(TestPutGet) {
    auto sc = makeLRU<std::string, int>(10, 4);
    sc->put("hello", 42);
    auto val = sc->get("hello");
    ASSERT_TRUE(val.has_value());
    ASSERT_EQ(val.value(), 42);
}

// =============================================================================
// Test: Get miss
// =============================================================================
TEST(TestGetMiss) {
    auto sc = makeLRU<std::string, int>(10, 4);
    auto val = sc->get("nope");
    ASSERT_FALSE(val.has_value());
}

// =============================================================================
// Test: Put update
// =============================================================================
TEST(TestPutUpdate) {
    auto sc = makeLRU<std::string, int>(10, 4);
    sc->put("key", 1);
    sc->put("key", 99);
    ASSERT_EQ(sc->size(), 1u);
    ASSERT_EQ(sc->get("key").value(), 99);
}

// =============================================================================
// Test: Remove
// =============================================================================
TEST(TestRemove) {
    auto sc = makeLRU<std::string, int>(10, 4);
    sc->put("A", 1);
    sc->put("B", 2);

    ASSERT_TRUE(sc->remove("A"));
    ASSERT_FALSE(sc->contains("A"));
    ASSERT_TRUE(sc->contains("B"));
    ASSERT_EQ(sc->size(), 1u);
}

// =============================================================================
// Test: Remove non-existent
// =============================================================================
TEST(TestRemoveNonExistent) {
    auto sc = makeLRU<std::string, int>(10, 4);
    sc->put("A", 1);
    ASSERT_FALSE(sc->remove("Z"));
    ASSERT_EQ(sc->size(), 1u);
}

// =============================================================================
// Test: Keys are distributed across shards
// =============================================================================
TEST(TestKeyDistribution) {
    auto sc = makeLRU<int, int>(100, 4);

    // Insert 100 keys
    for (int i = 0; i < 100; ++i) {
        sc->put(i, i);
    }

    // Total should be ≤ 100 (some shards may have evicted)
    ASSERT_TRUE(sc->size() <= 100u);

    // Each shard should have some keys (with 100 keys across 4 shards,
    // hash distribution should give each shard ~25 keys)
    for (size_t i = 0; i < 4; ++i) {
        ASSERT_TRUE(sc->shardSize(i) > 0);
    }
}

// =============================================================================
// Test: Eviction happens per-shard
// =============================================================================
TEST(TestPerShardEviction) {
    // 4 shards, 2 capacity each = 8 total
    auto sc = makeLRU<int, int>(8, 4);

    // Insert many keys — each shard should individually evict when it fills up
    for (int i = 0; i < 100; ++i) {
        sc->put(i, i);
    }

    // Total size should be at most 8 (total capacity)
    ASSERT_TRUE(sc->size() <= 8u);

    // Each shard should be at most its capacity (2)
    for (size_t i = 0; i < 4; ++i) {
        ASSERT_TRUE(sc->shardSize(i) <= sc->shardCapacity(i));
    }
}

// =============================================================================
// Test: Contains
// =============================================================================
TEST(TestContains) {
    auto sc = makeLRU<std::string, int>(10, 2);
    sc->put("A", 1);
    ASSERT_TRUE(sc->contains("A"));
    ASSERT_FALSE(sc->contains("B"));
}

// =============================================================================
// Test: Hot-swap across all shards (LRU → LFU)
// =============================================================================
TEST(TestHotSwapLRUtoLFU) {
    auto sc = makeLRU<std::string, int>(12, 4);

    sc->put("A", 1);
    sc->put("B", 2);
    sc->put("C", 3);

    // Swap to LFU
    sc->setPolicy([](size_t cap) {
        return std::make_unique<LFUPolicy<std::string>>(cap);
    });

    ASSERT_EQ(sc->policyName(), std::string("LFU"));

    // All data preserved
    ASSERT_EQ(sc->get("A").value(), 1);
    ASSERT_EQ(sc->get("B").value(), 2);
    ASSERT_EQ(sc->get("C").value(), 3);
}

// =============================================================================
// Test: Hot-swap to ARC
// =============================================================================
TEST(TestHotSwapToARC) {
    auto sc = makeLRU<std::string, int>(9, 3);

    sc->put("X", 10);
    sc->put("Y", 20);

    sc->setPolicy([](size_t cap) {
        return std::make_unique<ARCPolicy<std::string>>(cap);
    });

    ASSERT_EQ(sc->policyName(), std::string("ARC"));
    ASSERT_EQ(sc->get("X").value(), 10);
    ASSERT_EQ(sc->get("Y").value(), 20);
}

// =============================================================================
// Test: Observer receives events from all shards
// =============================================================================
TEST(TestObserverAllShards) {
    auto sc = makeLRU<int, int>(12, 4);
    TelemetryCollector telemetry;
    sc->addObserver(&telemetry);

    // Insert keys that will distribute across shards
    for (int i = 0; i < 12; ++i) {
        sc->put(i, i * 10);
    }

    // Get some hits and misses
    for (int i = 0; i < 6; ++i) {
        sc->get(i);   // May be hits (if still in cache)
    }
    for (int i = 100; i < 106; ++i) {
        sc->get(i);   // Definite misses
    }

    // Observer should have received events from all shards
    ASSERT_TRUE(telemetry.totalMisses() >= 6u);  // At least 6 definite misses
}

// =============================================================================
// Test: Remove observer
// =============================================================================
TEST(TestRemoveObserver) {
    auto sc = makeLRU<std::string, int>(10, 2);
    TelemetryCollector telemetry;
    sc->addObserver(&telemetry);

    sc->get("miss1");  // miss
    ASSERT_EQ(telemetry.totalMisses(), 1u);

    sc->removeObserver(&telemetry);

    sc->get("miss2");  // miss — but observer removed
    ASSERT_EQ(telemetry.totalMisses(), 1u);  // No increase
}

// =============================================================================
// Test: Memory overhead across shards
// =============================================================================
TEST(TestMemoryOverhead) {
    auto sc = makeLRU<std::string, int>(100, 4);
    size_t empty = sc->memoryOverhead();
    ASSERT_TRUE(empty > 0);

    for (int i = 0; i < 50; ++i) {
        sc->put(std::to_string(i), i);
    }
    size_t loaded = sc->memoryOverhead();
    ASSERT_TRUE(loaded > empty);
}

// =============================================================================
// Test: Multi-threaded put correctness
// =============================================================================
TEST(TestMultiThreadedPut) {
    auto sc = makeLRU<int, int>(1000, 8);

    // 4 threads, each inserting 250 keys (non-overlapping ranges)
    std::vector<std::thread> threads;
    for (int t = 0; t < 4; ++t) {
        threads.emplace_back([&sc, t]() {
            for (int i = t * 250; i < (t + 1) * 250; ++i) {
                sc->put(i, i * 10);
            }
        });
    }
    for (auto& t : threads) t.join();

    ASSERT_EQ(sc->size(), 1000u);

    // All keys should be retrievable
    for (int i = 0; i < 1000; ++i) {
        auto val = sc->get(i);
        ASSERT_TRUE(val.has_value());
        ASSERT_EQ(val.value(), i * 10);
    }
}

// =============================================================================
// Test: Multi-threaded get correctness
// =============================================================================
TEST(TestMultiThreadedGet) {
    auto sc = makeLRU<int, int>(500, 8);

    // Pre-populate
    for (int i = 0; i < 500; ++i) {
        sc->put(i, i);
    }

    // 4 threads, each reading all 500 keys concurrently
    std::atomic<int> total_hits{0};
    std::vector<std::thread> threads;
    for (int t = 0; t < 4; ++t) {
        threads.emplace_back([&sc, &total_hits]() {
            int hits = 0;
            for (int i = 0; i < 500; ++i) {
                if (sc->get(i).has_value()) ++hits;
            }
            total_hits += hits;
        });
    }
    for (auto& t : threads) t.join();

    // All 4 threads × 500 keys = 2000 hits (all keys should be present)
    ASSERT_EQ(total_hits.load(), 2000);
}

// =============================================================================
// Test: Multi-threaded mixed put/get
// =============================================================================
TEST(TestMultiThreadedMixed) {
    auto sc = makeLRU<int, int>(200, 4);

    // Thread 0-1: writers
    // Thread 2-3: readers
    std::vector<std::thread> threads;

    // Writers
    for (int t = 0; t < 2; ++t) {
        threads.emplace_back([&sc, t]() {
            for (int i = t * 100; i < (t + 1) * 100; ++i) {
                sc->put(i, i);
            }
        });
    }

    // Readers (read keys 0-199, may get misses for keys not yet written)
    std::atomic<int> reads_done{0};
    for (int t = 0; t < 2; ++t) {
        threads.emplace_back([&sc, &reads_done]() {
            for (int i = 0; i < 200; ++i) {
                sc->get(i);  // May or may not hit — just should not crash
                reads_done++;
            }
        });
    }

    for (auto& t : threads) t.join();

    // Just verify no crashes and cache is in valid state
    ASSERT_TRUE(sc->size() <= 200u);
    ASSERT_EQ(reads_done.load(), 400);
}

// =============================================================================
// Test: Large-scale with eviction
// =============================================================================
TEST(TestLargeScaleWithEviction) {
    auto sc = makeLRU<int, int>(500, 8);
    TelemetryCollector telemetry;
    sc->addObserver(&telemetry);

    // Insert 2000 keys into 500-capacity cache
    for (int i = 0; i < 2000; ++i) {
        sc->put(i, i);
    }

    ASSERT_TRUE(sc->size() <= 500u);
    ASSERT_TRUE(telemetry.evictionCount() > 0u);

    // Each shard should be within its capacity
    for (size_t i = 0; i < 8; ++i) {
        ASSERT_TRUE(sc->shardSize(i) <= sc->shardCapacity(i));
    }
}

// =============================================================================
// Test: All three policy types with sharding
// =============================================================================
TEST(TestAllPoliciesSharded) {
    // Test LRU
    {
        ShardedCache<std::string, int> sc(9, 3,
            [](size_t cap) { return std::make_unique<LRUPolicy<std::string>>(cap); });
        sc.put("A", 1);
        ASSERT_EQ(sc.get("A").value(), 1);
        ASSERT_EQ(sc.policyName(), std::string("LRU"));
    }

    // Test LFU
    {
        ShardedCache<std::string, int> sc(9, 3,
            [](size_t cap) { return std::make_unique<LFUPolicy<std::string>>(cap); });
        sc.put("A", 1);
        ASSERT_EQ(sc.get("A").value(), 1);
        ASSERT_EQ(sc.policyName(), std::string("LFU"));
    }

    // Test ARC
    {
        ShardedCache<std::string, int> sc(9, 3,
            [](size_t cap) { return std::make_unique<ARCPolicy<std::string>>(cap); });
        sc.put("A", 1);
        ASSERT_EQ(sc.get("A").value(), 1);
        ASSERT_EQ(sc.policyName(), std::string("ARC"));
    }
}

// =============================================================================
// Test: Single shard (degenerates to regular cache)
// =============================================================================
TEST(TestSingleShard) {
    auto sc = makeLRU<std::string, int>(5, 1);
    ASSERT_EQ(sc->numShards(), 1u);
    ASSERT_EQ(sc->shardCapacity(0), 5u);

    sc->put("A", 1);
    sc->put("B", 2);
    sc->put("C", 3);
    ASSERT_EQ(sc->size(), 3u);
    ASSERT_EQ(sc->get("A").value(), 1);
}

// =============================================================================
// Main
// =============================================================================
int main() {
    std::cout << "=== Sharded Cache Test Suite ===" << std::endl;

    RUN_TEST(TestConstruction);
    RUN_TEST(TestEvenCapacity);
    RUN_TEST(TestUnevenCapacity);
    RUN_TEST(TestPutGet);
    RUN_TEST(TestGetMiss);
    RUN_TEST(TestPutUpdate);
    RUN_TEST(TestRemove);
    RUN_TEST(TestRemoveNonExistent);
    RUN_TEST(TestKeyDistribution);
    RUN_TEST(TestPerShardEviction);
    RUN_TEST(TestContains);
    RUN_TEST(TestHotSwapLRUtoLFU);
    RUN_TEST(TestHotSwapToARC);
    RUN_TEST(TestObserverAllShards);
    RUN_TEST(TestRemoveObserver);
    RUN_TEST(TestMemoryOverhead);
    RUN_TEST(TestMultiThreadedPut);
    RUN_TEST(TestMultiThreadedGet);
    RUN_TEST(TestMultiThreadedMixed);
    RUN_TEST(TestLargeScaleWithEviction);
    RUN_TEST(TestAllPoliciesSharded);
    RUN_TEST(TestSingleShard);

    std::cout << "\n=== All 22 tests PASSED ===" << std::endl;
    return 0;
}

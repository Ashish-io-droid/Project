/// @file test_lfu.cpp
/// @brief Comprehensive unit tests for O(1) LFUPolicy — verifies frequency
///        tracking, min_freq_ correctness, LRU tie-breaking, and all edge cases.

#include "cache/policies/lfu_policy.h"

#include <cassert>
#include <iostream>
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

// =============================================================================
// Test: Empty policy
// =============================================================================
TEST(TestEmpty) {
    LFUPolicy<std::string> lfu(3);
    ASSERT_EQ(lfu.size(), 0u);
    ASSERT_EQ(lfu.capacity(), 3u);
    ASSERT_EQ(lfu.name(), std::string("LFU"));
    ASSERT_TRUE(lfu.exportKeys().empty());
}

// =============================================================================
// Test: Single insert, no eviction
// =============================================================================
TEST(TestInsertSingle) {
    LFUPolicy<std::string> lfu(3);
    auto victim = lfu.onInsert("A");
    ASSERT_FALSE(victim.has_value());
    ASSERT_EQ(lfu.size(), 1u);
}

// =============================================================================
// Test: Fill to capacity, no eviction
// =============================================================================
TEST(TestFillToCapacity) {
    LFUPolicy<std::string> lfu(3);
    ASSERT_FALSE(lfu.onInsert("A").has_value());
    ASSERT_FALSE(lfu.onInsert("B").has_value());
    ASSERT_FALSE(lfu.onInsert("C").has_value());
    ASSERT_EQ(lfu.size(), 3u);
}

// =============================================================================
// Test: Evicts least frequently used key
// =============================================================================
TEST(TestEvictsLFU) {
    LFUPolicy<std::string> lfu(3);
    lfu.onInsert("A");  // freq: A=1
    lfu.onInsert("B");  // freq: A=1, B=1
    lfu.onInsert("C");  // freq: A=1, B=1, C=1

    // Access A and B — their frequency increases
    lfu.onAccess("A");  // freq: A=2, B=1, C=1
    lfu.onAccess("B");  // freq: A=2, B=2, C=1

    // Insert D — must evict. C has freq=1 (lowest)
    auto victim = lfu.onInsert("D");
    ASSERT_TRUE(victim.has_value());
    ASSERT_EQ(victim.value(), std::string("C"));
}

// =============================================================================
// Test: Tie-breaking by LRU (oldest at same frequency evicted first)
// =============================================================================
TEST(TestTieBreakingByLRU) {
    LFUPolicy<std::string> lfu(3);
    lfu.onInsert("A");  // freq=1, inserted first (oldest at freq=1)
    lfu.onInsert("B");  // freq=1, inserted second
    lfu.onInsert("C");  // freq=1, inserted third (newest at freq=1)

    // All have frequency 1. A was inserted first → A is the LRU at freq=1
    auto victim = lfu.onInsert("D");
    ASSERT_EQ(victim.value(), std::string("A"));  // A evicted (oldest at min freq)
}

// =============================================================================
// Test: Access updates tie-breaking order
// =============================================================================
TEST(TestAccessUpdatesTieBreaking) {
    LFUPolicy<std::string> lfu(3);
    lfu.onInsert("A");  // All at freq=1
    lfu.onInsert("B");
    lfu.onInsert("C");

    // Access A — now A has freq=2, B and C have freq=1
    // Among B and C at freq=1, B is older
    lfu.onAccess("A");

    auto victim = lfu.onInsert("D");
    ASSERT_EQ(victim.value(), std::string("B"));  // B is LRU at min_freq=1
}

// =============================================================================
// Test: Frequency promotion chain
// =============================================================================
TEST(TestFrequencyPromotion) {
    LFUPolicy<std::string> lfu(3);
    lfu.onInsert("A");    // A:1
    lfu.onInsert("B");    // B:1
    lfu.onInsert("C");    // C:1

    // Promote A to freq=4
    lfu.onAccess("A");    // A:2
    lfu.onAccess("A");    // A:3
    lfu.onAccess("A");    // A:4

    // Promote B to freq=2
    lfu.onAccess("B");    // B:2

    // C still at freq=1. Insert D → evict C (lowest freq)
    auto v1 = lfu.onInsert("D");
    ASSERT_EQ(v1.value(), std::string("C"));

    // Now: A:4, B:2, D:1. Insert E → evict D (lowest freq=1)
    auto v2 = lfu.onInsert("E");
    ASSERT_EQ(v2.value(), std::string("D"));

    // Now: A:4, B:2, E:1. Insert F → evict E (lowest freq=1)
    auto v3 = lfu.onInsert("F");
    ASSERT_EQ(v3.value(), std::string("E"));

    // Now: A:4, B:2, F:1. Insert G → evict F
    auto v4 = lfu.onInsert("G");
    ASSERT_EQ(v4.value(), std::string("F"));

    // Now: A:4, B:2, G:1. Insert H → evict G
    auto v5 = lfu.onInsert("H");
    ASSERT_EQ(v5.value(), std::string("G"));

    // Now: A:4, B:2, H:1. Access H twice → H:3. Insert I → evict B (freq=2)
    lfu.onAccess("H");   // H:2
    lfu.onAccess("H");   // H:3
    auto v6 = lfu.onInsert("I");
    ASSERT_EQ(v6.value(), std::string("B"));  // B has lowest freq=2
}

// =============================================================================
// Test: min_freq_ correctly tracks after emptying the minimum bucket
// =============================================================================
TEST(TestMinFreqTracking) {
    LFUPolicy<std::string> lfu(2);
    lfu.onInsert("A");    // A:1
    lfu.onInsert("B");    // B:1

    // Access both — both move to freq=2, freq-1 bucket empties
    lfu.onAccess("A");    // A:2 (freq-1 bucket has just B)
    lfu.onAccess("B");    // B:2 (freq-1 bucket empty, min_freq should be 2)

    // Now both at freq=2. Insert C → evict one at freq=2
    // A is older at freq=2 (was promoted first)
    auto victim = lfu.onInsert("C");
    ASSERT_EQ(victim.value(), std::string("A"));  // A is LRU at freq=2
}

// =============================================================================
// Test: min_freq_ resets to 1 on every insert
// =============================================================================
TEST(TestMinFreqResetsOnInsert) {
    LFUPolicy<std::string> lfu(2);
    lfu.onInsert("A");    // A:1
    lfu.onInsert("B");    // B:1

    // Access both to freq=5
    for (int i = 0; i < 4; ++i) {
        lfu.onAccess("A");
        lfu.onAccess("B");
    }
    // A:5, B:5

    // Insert C → evicts one at freq=5. C enters at freq=1.
    // After insert, min_freq_ should be 1 (C's frequency).
    auto v1 = lfu.onInsert("C");
    ASSERT_TRUE(v1.has_value());  // One of A/B evicted

    // Insert D → should evict C (freq=1), not the remaining freq=5 key
    auto v2 = lfu.onInsert("D");
    ASSERT_EQ(v2.value(), std::string("C"));  // C at freq=1 is evicted
}

// =============================================================================
// Test: Consecutive evictions at same frequency
// =============================================================================
TEST(TestConsecutiveEvictions) {
    LFUPolicy<std::string> lfu(3);
    lfu.onInsert("A");  // All at freq=1
    lfu.onInsert("B");
    lfu.onInsert("C");

    // Insert D → evict A (oldest at freq=1)
    ASSERT_EQ(lfu.onInsert("D").value(), std::string("A"));
    // Insert E → evict B (next oldest at freq=1, since D is newest)
    ASSERT_EQ(lfu.onInsert("E").value(), std::string("B"));
    // Insert F → evict C (next)
    ASSERT_EQ(lfu.onInsert("F").value(), std::string("C"));
}

// =============================================================================
// Test: Remove a key explicitly
// =============================================================================
TEST(TestRemove) {
    LFUPolicy<std::string> lfu(3);
    lfu.onInsert("A");
    lfu.onInsert("B");
    lfu.onInsert("C");

    lfu.remove("B");
    ASSERT_EQ(lfu.size(), 2u);

    // Insert D — no eviction needed (size=2 < cap=3)
    auto victim = lfu.onInsert("D");
    ASSERT_FALSE(victim.has_value());
    ASSERT_EQ(lfu.size(), 3u);
}

// =============================================================================
// Test: Remove non-existent key is a no-op
// =============================================================================
TEST(TestRemoveNonExistent) {
    LFUPolicy<std::string> lfu(3);
    lfu.onInsert("A");
    lfu.remove("Z");  // No-op
    ASSERT_EQ(lfu.size(), 1u);
}

// =============================================================================
// Test: Remove the most frequent key
// =============================================================================
TEST(TestRemoveMostFrequent) {
    LFUPolicy<std::string> lfu(3);
    lfu.onInsert("A");
    lfu.onInsert("B");
    lfu.onInsert("C");

    // Make A the most frequent
    lfu.onAccess("A");
    lfu.onAccess("A");
    lfu.onAccess("A");  // A:4

    // Remove A explicitly
    lfu.remove("A");
    ASSERT_EQ(lfu.size(), 2u);

    // Now B and C at freq=1. Insert D → no eviction (size=2 < cap=3)
    auto victim = lfu.onInsert("D");
    ASSERT_FALSE(victim.has_value());
}

// =============================================================================
// Test: Warm insert skips eviction
// =============================================================================
TEST(TestWarmInsert) {
    LFUPolicy<std::string> lfu(3);
    lfu.onWarmInsert("A");
    lfu.onWarmInsert("B");
    lfu.onWarmInsert("C");
    lfu.onWarmInsert("D");
    lfu.onWarmInsert("E");

    // Size exceeds capacity — allowed during warm-up
    ASSERT_EQ(lfu.size(), 5u);
}

// =============================================================================
// Test: Export keys
// =============================================================================
TEST(TestExportKeys) {
    LFUPolicy<std::string> lfu(5);
    lfu.onInsert("A");
    lfu.onInsert("B");
    lfu.onInsert("C");

    auto keys = lfu.exportKeys();
    ASSERT_EQ(keys.size(), 3u);

    // Verify all keys are present (order depends on HashMap iteration)
    std::sort(keys.begin(), keys.end());
    ASSERT_EQ(keys[0], std::string("A"));
    ASSERT_EQ(keys[1], std::string("B"));
    ASSERT_EQ(keys[2], std::string("C"));
}

// =============================================================================
// Test: Capacity of 1
// =============================================================================
TEST(TestCapacityOne) {
    LFUPolicy<std::string> lfu(1);

    auto v1 = lfu.onInsert("A");
    ASSERT_FALSE(v1.has_value());

    auto v2 = lfu.onInsert("B");
    ASSERT_EQ(v2.value(), std::string("A"));

    auto v3 = lfu.onInsert("C");
    ASSERT_EQ(v3.value(), std::string("B"));

    ASSERT_EQ(lfu.size(), 1u);
}

// =============================================================================
// Test: Clone creates a fresh instance
// =============================================================================
TEST(TestClone) {
    LFUPolicy<std::string> lfu(5);
    lfu.onInsert("A");
    lfu.onInsert("B");

    auto cloned = lfu.clone(10);
    ASSERT_EQ(cloned->name(), std::string("LFU"));
    ASSERT_EQ(cloned->size(), 0u);
    ASSERT_EQ(cloned->capacity(), 10u);
}

// =============================================================================
// Test: Memory overhead is non-zero and grows
// =============================================================================
TEST(TestMemoryOverhead) {
    LFUPolicy<std::string> lfu(100);
    size_t empty_overhead = lfu.memoryOverhead();
    ASSERT_TRUE(empty_overhead > 0);

    lfu.onInsert("A");
    lfu.onInsert("B");
    lfu.onInsert("C");
    size_t loaded_overhead = lfu.memoryOverhead();
    ASSERT_TRUE(loaded_overhead > empty_overhead);
}

// =============================================================================
// Test: Integer keys
// =============================================================================
TEST(TestIntegerKeys) {
    LFUPolicy<int> lfu(3);
    lfu.onInsert(10);
    lfu.onInsert(20);
    lfu.onInsert(30);

    lfu.onAccess(30);  // 30:2, others at 1

    auto victim = lfu.onInsert(40);
    // 10 is oldest at freq=1 → evicted
    ASSERT_EQ(victim.value(), 10);
}

// =============================================================================
// Test: Access non-existent key is a no-op
// =============================================================================
TEST(TestAccessNonExistent) {
    LFUPolicy<std::string> lfu(3);
    lfu.onInsert("A");
    lfu.onAccess("Z");  // Should not crash
    ASSERT_EQ(lfu.size(), 1u);
}

// =============================================================================
// Test: Large-scale correctness
// =============================================================================
TEST(TestLargeScale) {
    const size_t CAPACITY = 100;
    LFUPolicy<int> lfu(CAPACITY);

    // Insert 100 keys
    for (int i = 0; i < 100; ++i) {
        lfu.onInsert(i);
    }
    ASSERT_EQ(lfu.size(), CAPACITY);

    // Access keys 50-99 once each (they go to freq=2)
    for (int i = 50; i < 100; ++i) {
        lfu.onAccess(i);
    }

    // Now insert 50 new keys (100-149).
    // Keys 0-49 (freq=1) should be evicted before keys 50-99 (freq=2)
    for (int i = 100; i < 150; ++i) {
        auto victim = lfu.onInsert(i);
        ASSERT_TRUE(victim.has_value());
        int v = victim.value();
        // Victim should be from keys 0-49 (the freq=1 group)
        ASSERT_TRUE(v >= 0 && v < 50);
    }

    ASSERT_EQ(lfu.size(), CAPACITY);
}

// =============================================================================
// Test: Mixed operations — realistic usage pattern
// =============================================================================
TEST(TestMixedOperations) {
    LFUPolicy<std::string> lfu(4);

    // Phase 1: Fill cache
    lfu.onInsert("A");  // A:1
    lfu.onInsert("B");  // B:1
    lfu.onInsert("C");  // C:1
    lfu.onInsert("D");  // D:1

    // Phase 2: Create frequency disparity
    lfu.onAccess("A");  // A:2
    lfu.onAccess("A");  // A:3
    lfu.onAccess("B");  // B:2

    // Phase 3: Evict — C and D at freq=1. C is older → evicted
    auto v1 = lfu.onInsert("E");
    ASSERT_EQ(v1.value(), std::string("C"));  // E:1, D:1, B:2, A:3

    // Phase 4: Remove highest freq key
    lfu.remove("A");  // D:1, B:2, E:1

    // Phase 5: Insert — no eviction (size=3 < cap=4)
    auto v2 = lfu.onInsert("F");
    ASSERT_FALSE(v2.has_value());  // D:1, E:1, F:1, B:2

    // Phase 6: Evict — D is oldest at freq=1
    auto v3 = lfu.onInsert("G");
    ASSERT_EQ(v3.value(), std::string("D"));

    ASSERT_EQ(lfu.size(), 4u);
}

// =============================================================================
// Test: Evict all and refill
// =============================================================================
TEST(TestEvictAllAndRefill) {
    LFUPolicy<std::string> lfu(2);
    lfu.onInsert("A");
    lfu.onInsert("B");

    lfu.remove("A");
    lfu.remove("B");
    ASSERT_EQ(lfu.size(), 0u);

    // Refill
    auto v1 = lfu.onInsert("C");
    ASSERT_FALSE(v1.has_value());
    auto v2 = lfu.onInsert("D");
    ASSERT_FALSE(v2.has_value());
    ASSERT_EQ(lfu.size(), 2u);
}

// =============================================================================
// Test: All keys at same high frequency, tie-break by recency
// =============================================================================
TEST(TestAllSameFrequencyTieBreak) {
    LFUPolicy<std::string> lfu(3);
    lfu.onInsert("A");
    lfu.onInsert("B");
    lfu.onInsert("C");

    // Access all once: A, B, C all at freq=2
    lfu.onAccess("A");
    lfu.onAccess("B");
    lfu.onAccess("C");

    // All at freq=2. Tie-break by LRU within freq-2 bucket.
    // In freq-2 bucket, A was promoted first (oldest), then B, then C (newest).
    // So A is the LRU at freq=2 → evicted.
    auto victim = lfu.onInsert("D");
    ASSERT_EQ(victim.value(), std::string("A"));
}

// =============================================================================
// Main
// =============================================================================
int main() {
    std::cout << "=== LFU Policy Test Suite ===" << std::endl;

    RUN_TEST(TestEmpty);
    RUN_TEST(TestInsertSingle);
    RUN_TEST(TestFillToCapacity);
    RUN_TEST(TestEvictsLFU);
    RUN_TEST(TestTieBreakingByLRU);
    RUN_TEST(TestAccessUpdatesTieBreaking);
    RUN_TEST(TestFrequencyPromotion);
    RUN_TEST(TestMinFreqTracking);
    RUN_TEST(TestMinFreqResetsOnInsert);
    RUN_TEST(TestConsecutiveEvictions);
    RUN_TEST(TestRemove);
    RUN_TEST(TestRemoveNonExistent);
    RUN_TEST(TestRemoveMostFrequent);
    RUN_TEST(TestWarmInsert);
    RUN_TEST(TestExportKeys);
    RUN_TEST(TestCapacityOne);
    RUN_TEST(TestClone);
    RUN_TEST(TestMemoryOverhead);
    RUN_TEST(TestIntegerKeys);
    RUN_TEST(TestAccessNonExistent);
    RUN_TEST(TestLargeScale);
    RUN_TEST(TestMixedOperations);
    RUN_TEST(TestEvictAllAndRefill);
    RUN_TEST(TestAllSameFrequencyTieBreak);

    std::cout << "\n=== All 24 tests PASSED ===" << std::endl;
    return 0;
}

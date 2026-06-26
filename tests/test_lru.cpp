/// @file test_lru.cpp
/// @brief Comprehensive unit tests for LRUPolicy — verifies correctness of
///        the O(1) LRU eviction algorithm against hand-traced expected outputs.

#include "cache/policies/lru_policy.h"

#include <algorithm>
#include <cassert>
#include <iostream>
#include <optional>
#include <string>
#include <vector>

// =============================================================================
// Minimal test framework (no external dependencies)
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
    LRUPolicy<std::string> lru(3);
    ASSERT_EQ(lru.size(), 0u);
    ASSERT_EQ(lru.capacity(), 3u);
    ASSERT_EQ(lru.name(), std::string("LRU"));
    ASSERT_TRUE(lru.exportKeys().empty());
}

// =============================================================================
// Test: Single insert, no eviction
// =============================================================================
TEST(TestInsertSingle) {
    LRUPolicy<std::string> lru(3);
    auto victim = lru.onInsert("A");
    ASSERT_FALSE(victim.has_value());  // No eviction needed
    ASSERT_EQ(lru.size(), 1u);
}

// =============================================================================
// Test: Fill to capacity, no eviction
// =============================================================================
TEST(TestFillToCapacity) {
    LRUPolicy<std::string> lru(3);
    ASSERT_FALSE(lru.onInsert("A").has_value());
    ASSERT_FALSE(lru.onInsert("B").has_value());
    ASSERT_FALSE(lru.onInsert("C").has_value());
    ASSERT_EQ(lru.size(), 3u);
    // No eviction occurred
}

// =============================================================================
// Test: Eviction returns the least recently used key
// =============================================================================
TEST(TestEvictsLRU) {
    LRUPolicy<std::string> lru(3);
    lru.onInsert("A");  // DLL: [A]
    lru.onInsert("B");  // DLL: [B, A]
    lru.onInsert("C");  // DLL: [C, B, A]

    // Insert D — cache full, must evict. A is the LRU (tail).
    auto victim = lru.onInsert("D");
    ASSERT_TRUE(victim.has_value());
    ASSERT_EQ(victim.value(), std::string("A"));  // A was least recently used
    ASSERT_EQ(lru.size(), 3u);  // Size stays at capacity
}

// =============================================================================
// Test: Access promotes key, changing eviction order
// =============================================================================
TEST(TestAccessChangesEvictionOrder) {
    LRUPolicy<std::string> lru(3);
    lru.onInsert("A");  // DLL: [A]
    lru.onInsert("B");  // DLL: [B, A]
    lru.onInsert("C");  // DLL: [C, B, A]

    // Access A — moves it to MRU position
    lru.onAccess("A");  // DLL: [A, C, B]

    // Now B is the LRU, not A
    auto victim = lru.onInsert("D");
    ASSERT_TRUE(victim.has_value());
    ASSERT_EQ(victim.value(), std::string("B"));  // B is now LRU
    ASSERT_EQ(lru.size(), 3u);
}

// =============================================================================
// Test: Multiple accesses in sequence
// =============================================================================
TEST(TestMultipleAccesses) {
    LRUPolicy<std::string> lru(4);
    lru.onInsert("A");  // DLL: [A]
    lru.onInsert("B");  // DLL: [B, A]
    lru.onInsert("C");  // DLL: [C, B, A]
    lru.onInsert("D");  // DLL: [D, C, B, A]

    // Access A, then B — both promoted
    lru.onAccess("A");  // DLL: [A, D, C, B]
    lru.onAccess("B");  // DLL: [B, A, D, C]

    // C is now LRU
    auto v1 = lru.onInsert("E");
    ASSERT_EQ(v1.value(), std::string("C"));  // C evicted

    // D is now LRU
    auto v2 = lru.onInsert("F");
    ASSERT_EQ(v2.value(), std::string("D"));  // D evicted
}

// =============================================================================
// Test: Access the same key multiple times (idempotent)
// =============================================================================
TEST(TestRepeatedAccess) {
    LRUPolicy<std::string> lru(3);
    lru.onInsert("A");
    lru.onInsert("B");
    lru.onInsert("C");  // DLL: [C, B, A]

    // Access A three times — should be at MRU each time
    lru.onAccess("A");  // DLL: [A, C, B]
    lru.onAccess("A");  // DLL: [A, C, B]  (no-op, already at front)
    lru.onAccess("A");  // DLL: [A, C, B]  (no-op)

    auto victim = lru.onInsert("D");
    ASSERT_EQ(victim.value(), std::string("B"));  // B is still LRU
}

// =============================================================================
// Test: Consecutive evictions
// =============================================================================
TEST(TestConsecutiveEvictions) {
    LRUPolicy<std::string> lru(2);
    lru.onInsert("A");  // DLL: [A]
    lru.onInsert("B");  // DLL: [B, A]

    auto v1 = lru.onInsert("C");  // Evict A. DLL: [C, B]
    ASSERT_EQ(v1.value(), std::string("A"));

    auto v2 = lru.onInsert("D");  // Evict B. DLL: [D, C]
    ASSERT_EQ(v2.value(), std::string("B"));

    auto v3 = lru.onInsert("E");  // Evict C. DLL: [E, D]
    ASSERT_EQ(v3.value(), std::string("C"));

    ASSERT_EQ(lru.size(), 2u);
}

// =============================================================================
// Test: Remove a key explicitly
// =============================================================================
TEST(TestRemove) {
    LRUPolicy<std::string> lru(3);
    lru.onInsert("A");
    lru.onInsert("B");
    lru.onInsert("C");  // DLL: [C, B, A]

    lru.remove("B");    // DLL: [C, A], size=2
    ASSERT_EQ(lru.size(), 2u);

    // Insert D — no eviction needed (size=2 < cap=3)
    auto victim = lru.onInsert("D");
    ASSERT_FALSE(victim.has_value());
    ASSERT_EQ(lru.size(), 3u);
}

// =============================================================================
// Test: Remove then evict
// =============================================================================
TEST(TestRemoveThenEvict) {
    LRUPolicy<std::string> lru(3);
    lru.onInsert("A");
    lru.onInsert("B");
    lru.onInsert("C");  // DLL: [C, B, A]

    lru.remove("A");    // DLL: [C, B], size=2

    // Insert two more — first no eviction, second triggers eviction
    auto v1 = lru.onInsert("D");  // DLL: [D, C, B], size=3
    ASSERT_FALSE(v1.has_value());

    auto v2 = lru.onInsert("E");  // Evict B (LRU). DLL: [E, D, C]
    ASSERT_EQ(v2.value(), std::string("B"));
}

// =============================================================================
// Test: Remove non-existent key is a no-op
// =============================================================================
TEST(TestRemoveNonExistent) {
    LRUPolicy<std::string> lru(3);
    lru.onInsert("A");
    lru.onInsert("B");
    ASSERT_EQ(lru.size(), 2u);

    lru.remove("Z");  // Z doesn't exist — should be safe no-op
    ASSERT_EQ(lru.size(), 2u);
}

// =============================================================================
// Test: Export keys in insertion order (oldest first)
// =============================================================================
TEST(TestExportKeysOrder) {
    LRUPolicy<std::string> lru(5);
    lru.onInsert("X");
    lru.onInsert("Y");
    lru.onInsert("Z");

    auto keys = lru.exportKeys();
    // Oldest first: X was inserted first
    ASSERT_EQ(keys.size(), 3u);
    ASSERT_EQ(keys[0], std::string("X"));
    ASSERT_EQ(keys[1], std::string("Y"));
    ASSERT_EQ(keys[2], std::string("Z"));
}

// =============================================================================
// Test: Export keys after accesses (access doesn't change insertion order export)
// =============================================================================
TEST(TestExportKeysAfterAccess) {
    LRUPolicy<std::string> lru(5);
    lru.onInsert("A");
    lru.onInsert("B");
    lru.onInsert("C");

    lru.onAccess("A");  // A moves to MRU, but export is based on DLL order

    auto keys = lru.exportKeys();
    // DLL order is now: [A, C, B] (MRU→LRU)
    // Export reverses this to LRU→MRU: [B, C, A]
    ASSERT_EQ(keys.size(), 3u);
    ASSERT_EQ(keys[0], std::string("B"));
    ASSERT_EQ(keys[1], std::string("C"));
    ASSERT_EQ(keys[2], std::string("A"));
}

// =============================================================================
// Test: Warm insert skips eviction
// =============================================================================
TEST(TestWarmInsert) {
    LRUPolicy<std::string> lru(3);

    // Warm-insert 5 keys into a capacity-3 policy — no eviction should occur
    lru.onWarmInsert("A");
    lru.onWarmInsert("B");
    lru.onWarmInsert("C");
    lru.onWarmInsert("D");
    lru.onWarmInsert("E");

    // Size exceeds capacity — that's fine for warm-up
    ASSERT_EQ(lru.size(), 5u);
}

// =============================================================================
// Test: Capacity of 1
// =============================================================================
TEST(TestCapacityOne) {
    LRUPolicy<std::string> lru(1);

    auto v1 = lru.onInsert("A");
    ASSERT_FALSE(v1.has_value());
    ASSERT_EQ(lru.size(), 1u);

    // Every new insert evicts the previous key
    auto v2 = lru.onInsert("B");
    ASSERT_EQ(v2.value(), std::string("A"));
    ASSERT_EQ(lru.size(), 1u);

    auto v3 = lru.onInsert("C");
    ASSERT_EQ(v3.value(), std::string("B"));
    ASSERT_EQ(lru.size(), 1u);
}

// =============================================================================
// Test: Clone creates a fresh instance
// =============================================================================
TEST(TestClone) {
    LRUPolicy<std::string> lru(5);
    lru.onInsert("A");
    lru.onInsert("B");

    auto cloned = lru.clone(10);
    ASSERT_EQ(cloned->name(), std::string("LRU"));
    ASSERT_EQ(cloned->size(), 0u);       // Clone is empty
    ASSERT_EQ(cloned->capacity(), 10u);  // New capacity
}

// =============================================================================
// Test: Memory overhead is non-zero and increases with size
// =============================================================================
TEST(TestMemoryOverhead) {
    LRUPolicy<std::string> lru(100);
    size_t empty_overhead = lru.memoryOverhead();
    ASSERT_TRUE(empty_overhead > 0);  // Sentinels + bucket array

    lru.onInsert("A");
    lru.onInsert("B");
    lru.onInsert("C");
    size_t loaded_overhead = lru.memoryOverhead();
    ASSERT_TRUE(loaded_overhead > empty_overhead);  // More nodes = more memory
}

// =============================================================================
// Test: Integer keys
// =============================================================================
TEST(TestIntegerKeys) {
    LRUPolicy<int> lru(3);
    lru.onInsert(10);
    lru.onInsert(20);
    lru.onInsert(30);

    lru.onAccess(10);  // Promote 10

    auto victim = lru.onInsert(40);
    ASSERT_EQ(victim.value(), 20);  // 20 is now LRU (not 10, which was accessed)
}

// =============================================================================
// Test: Large-scale correctness
// =============================================================================
TEST(TestLargeScale) {
    const size_t CAPACITY = 1000;
    const size_t TOTAL_INSERTS = 5000;
    LRUPolicy<int> lru(CAPACITY);

    // Insert 5000 keys — first 4000 should be evicted
    for (size_t i = 0; i < TOTAL_INSERTS; ++i) {
        lru.onInsert(static_cast<int>(i));
    }

    ASSERT_EQ(lru.size(), CAPACITY);

    // The remaining keys should be [4000, 4001, ..., 4999]
    auto keys = lru.exportKeys();
    ASSERT_EQ(keys.size(), CAPACITY);

    // Oldest remaining key should be 4000
    ASSERT_EQ(keys[0], 4000);
    // Newest key should be 4999
    ASSERT_EQ(keys[CAPACITY - 1], 4999);
}

// =============================================================================
// Test: Full eviction + refill cycle
// =============================================================================
TEST(TestEvictAllAndRefill) {
    LRUPolicy<std::string> lru(2);
    lru.onInsert("A");
    lru.onInsert("B");

    // Remove both explicitly
    lru.remove("A");
    lru.remove("B");
    ASSERT_EQ(lru.size(), 0u);

    // Refill — should work normally
    auto v1 = lru.onInsert("C");
    ASSERT_FALSE(v1.has_value());
    auto v2 = lru.onInsert("D");
    ASSERT_FALSE(v2.has_value());
    ASSERT_EQ(lru.size(), 2u);

    auto v3 = lru.onInsert("E");
    ASSERT_EQ(v3.value(), std::string("C"));
}

// =============================================================================
// Test: Mixed operations — realistic usage pattern
// =============================================================================
TEST(TestMixedOperations) {
    LRUPolicy<std::string> lru(4);

    // Phase 1: Fill cache
    lru.onInsert("A");  // [A]
    lru.onInsert("B");  // [B, A]
    lru.onInsert("C");  // [C, B, A]
    lru.onInsert("D");  // [D, C, B, A]

    // Phase 2: Access pattern
    lru.onAccess("B");  // [B, D, C, A]
    lru.onAccess("A");  // [A, B, D, C]

    // Phase 3: Insert with eviction — C is LRU
    auto v1 = lru.onInsert("E");
    ASSERT_EQ(v1.value(), std::string("C"));  // [E, A, B, D]

    // Phase 4: Remove from middle
    lru.remove("B");    // [E, A, D], size=3

    // Phase 5: Insert without eviction (below capacity)
    auto v2 = lru.onInsert("F");
    ASSERT_FALSE(v2.has_value());  // [F, E, A, D], size=4

    // Phase 6: Access and evict
    lru.onAccess("D");  // [D, F, E, A]
    auto v3 = lru.onInsert("G");
    ASSERT_EQ(v3.value(), std::string("A"));  // A is LRU → [G, D, F, E]

    ASSERT_EQ(lru.size(), 4u);
}

// =============================================================================
// Test: Access on non-existent key is a no-op
// =============================================================================
TEST(TestAccessNonExistent) {
    LRUPolicy<std::string> lru(3);
    lru.onInsert("A");
    lru.onInsert("B");

    // Access a key that doesn't exist — should not crash
    lru.onAccess("Z");
    ASSERT_EQ(lru.size(), 2u);  // Nothing changed
}

// =============================================================================
// Main — run all tests
// =============================================================================
int main() {
    std::cout << "=== LRU Policy Test Suite ===" << std::endl;

    RUN_TEST(TestEmpty);
    RUN_TEST(TestInsertSingle);
    RUN_TEST(TestFillToCapacity);
    RUN_TEST(TestEvictsLRU);
    RUN_TEST(TestAccessChangesEvictionOrder);
    RUN_TEST(TestMultipleAccesses);
    RUN_TEST(TestRepeatedAccess);
    RUN_TEST(TestConsecutiveEvictions);
    RUN_TEST(TestRemove);
    RUN_TEST(TestRemoveThenEvict);
    RUN_TEST(TestRemoveNonExistent);
    RUN_TEST(TestExportKeysOrder);
    RUN_TEST(TestExportKeysAfterAccess);
    RUN_TEST(TestWarmInsert);
    RUN_TEST(TestCapacityOne);
    RUN_TEST(TestClone);
    RUN_TEST(TestMemoryOverhead);
    RUN_TEST(TestIntegerKeys);
    RUN_TEST(TestLargeScale);
    RUN_TEST(TestEvictAllAndRefill);
    RUN_TEST(TestMixedOperations);
    RUN_TEST(TestAccessNonExistent);

    std::cout << "\n=== All 22 tests PASSED ===" << std::endl;
    return 0;
}

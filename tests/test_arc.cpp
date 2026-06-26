/// @file test_arc.cpp
/// @brief Comprehensive unit tests for ARCPolicy — verifies the full ARC
///        algorithm: 4-list management, adaptive p, REPLACE subroutine,
///        ghost list behavior, and all edge cases.
///
/// Test methodology: Each test traces through the exact state of T1, T2, B1, B2
/// and p after every operation, matching hand-computed expected values.

#include "cache/policies/arc_policy.h"

#include <algorithm>
#include <cassert>
#include <cmath>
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
// Test: Empty policy
// =============================================================================
TEST(TestEmpty) {
    ARCPolicy<std::string> arc(3);
    ASSERT_EQ(arc.size(), 0u);
    ASSERT_EQ(arc.capacity(), 3u);
    ASSERT_EQ(arc.name(), std::string("ARC"));
    ASSERT_EQ(arc.t1Size(), 0u);
    ASSERT_EQ(arc.t2Size(), 0u);
    ASSERT_EQ(arc.b1Size(), 0u);
    ASSERT_EQ(arc.b2Size(), 0u);
    ASSERT_NEAR(arc.getP(), 0.0, 0.001);
    ASSERT_TRUE(arc.exportKeys().empty());
}

// =============================================================================
// Test: Basic inserts go to T1
// =============================================================================
TEST(TestInsertsGoToT1) {
    ARCPolicy<std::string> arc(3);

    ASSERT_FALSE(arc.onInsert("A").has_value());  // T1: [A]
    ASSERT_EQ(arc.t1Size(), 1u);
    ASSERT_EQ(arc.t2Size(), 0u);

    ASSERT_FALSE(arc.onInsert("B").has_value());  // T1: [B, A]
    ASSERT_EQ(arc.t1Size(), 2u);

    ASSERT_FALSE(arc.onInsert("C").has_value());  // T1: [C, B, A]
    ASSERT_EQ(arc.t1Size(), 3u);
    ASSERT_EQ(arc.size(), 3u);
}

// =============================================================================
// Test: Access promotes T1 → T2
// =============================================================================
TEST(TestAccessPromotesToT2) {
    ARCPolicy<std::string> arc(3);
    arc.onInsert("A");  // T1: [A]
    arc.onInsert("B");  // T1: [B, A]
    arc.onInsert("C");  // T1: [C, B, A]

    // Access A → promote from T1 to T2
    arc.onAccess("A");
    ASSERT_EQ(arc.t1Size(), 2u);  // T1: [C, B]
    ASSERT_EQ(arc.t2Size(), 1u);  // T2: [A]
    ASSERT_EQ(arc.size(), 3u);
}

// =============================================================================
// Test: Access within T2 refreshes position (no list change)
// =============================================================================
TEST(TestAccessRefreshesT2) {
    ARCPolicy<std::string> arc(3);
    arc.onInsert("A");
    arc.onInsert("B");
    arc.onInsert("C");

    arc.onAccess("A");  // A: T1→T2
    arc.onAccess("B");  // B: T1→T2

    // Now: T1: [C], T2: [B, A]
    ASSERT_EQ(arc.t1Size(), 1u);
    ASSERT_EQ(arc.t2Size(), 2u);

    // Access A again — stays in T2, just moves to front
    arc.onAccess("A");
    ASSERT_EQ(arc.t1Size(), 1u);  // Unchanged
    ASSERT_EQ(arc.t2Size(), 2u);  // Unchanged
}

// =============================================================================
// Test: Eviction via REPLACE creates ghost in B1
// =============================================================================
TEST(TestEvictionCreatesGhost) {
    ARCPolicy<std::string> arc(3);
    arc.onInsert("A");  // T1: [A]
    arc.onInsert("B");  // T1: [B, A]
    arc.onInsert("C");  // T1: [C, B, A], p=0

    // Promote A to T2 so that |T1| < c (needed for REPLACE path)
    arc.onAccess("A");  // T1: [C, B], T2: [A]

    // Insert D — cache full. |T1|+|B1|=2 < c=3, total_t=3 >= c → REPLACE
    // REPLACE(false): |T1|=2 > p=0 → evict LRU of T1 = B → ghost B into B1
    auto v1 = arc.onInsert("D");
    ASSERT_TRUE(v1.has_value());
    ASSERT_EQ(v1.value(), std::string("B"));

    // B should now be a ghost in B1
    ASSERT_EQ(arc.t1Size(), 2u);  // T1: [D, C]
    ASSERT_EQ(arc.t2Size(), 1u);  // T2: [A]
    ASSERT_EQ(arc.b1Size(), 1u);  // B1: [B] ← ghosted!
    ASSERT_EQ(arc.size(), 3u);
}

// =============================================================================
// Test: Full verification trace from the verification report
// =============================================================================
TEST(TestVerificationTrace) {
    ARCPolicy<std::string> arc(3);
    // p=0

    // Step 1: Insert A — Case 4, no eviction
    ASSERT_FALSE(arc.onInsert("A").has_value());
    // T1: [A], T2: [], B1: [], B2: [], p=0

    // Step 2: Insert B
    ASSERT_FALSE(arc.onInsert("B").has_value());
    // T1: [B, A], T2: [], B1: [], B2: [], p=0

    // Step 3: Insert C
    ASSERT_FALSE(arc.onInsert("C").has_value());
    // T1: [C, B, A], T2: [], B1: [], B2: [], p=0

    // Step 4: Access A → promote T1→T2
    arc.onAccess("A");
    // T1: [C, B], T2: [A], B1: [], B2: [], p=0
    ASSERT_EQ(arc.t1Size(), 2u);
    ASSERT_EQ(arc.t2Size(), 1u);

    // Step 5: Insert D — Case 4
    // |T1|+|B1|=2 < c=3, total_t = 2+1 = 3 >= c → need REPLACE
    // REPLACE(false): |T1|=2 > p=0 → evict LRU of T1 = B → ghost B into B1
    auto v1 = arc.onInsert("D");
    ASSERT_TRUE(v1.has_value());
    ASSERT_EQ(v1.value(), std::string("B"));
    // T1: [D, C], T2: [A], B1: [B], B2: [], p=0
    ASSERT_EQ(arc.t1Size(), 2u);
    ASSERT_EQ(arc.t2Size(), 1u);
    ASSERT_EQ(arc.b1Size(), 1u);

    // Step 6: Insert B again — B ∈ B1! → CASE 2 (ghost hit)
    // δ1 = max(1, |B2|/|B1|) = max(1, 0/1) = 1
    // p = min(0+1, 3) = 1
    // REPLACE(false): |T1|=2 > p=1 → evict LRU of T1 = C → ghost C into B1
    // Remove B from B1, insert B into T2
    auto v2 = arc.onInsert("B");
    ASSERT_TRUE(v2.has_value());
    ASSERT_EQ(v2.value(), std::string("C"));
    // T1: [D], T2: [B, A], B1: [C], B2: [], p=1
    ASSERT_EQ(arc.t1Size(), 1u);
    ASSERT_EQ(arc.t2Size(), 2u);
    ASSERT_EQ(arc.b1Size(), 1u);  // C ghosted, B was removed from B1
    ASSERT_NEAR(arc.getP(), 1.0, 0.001);
}

// =============================================================================
// Test: B2 ghost hit decreases p
// =============================================================================
TEST(TestB2GhostHitDecreasesP) {
    ARCPolicy<std::string> arc(2);
    // p=0

    arc.onInsert("A");   // T1: [A]
    arc.onInsert("B");   // T1: [B, A]

    // Access both → promote to T2
    arc.onAccess("A");   // T1: [B], T2: [A]
    arc.onAccess("B");   // T1: [], T2: [B, A]

    // Insert C — cache full, T1 empty, |T1|=0 ≤ p=0 → evict LRU of T2 = A
    auto v1 = arc.onInsert("C");
    ASSERT_EQ(v1.value(), std::string("A"));
    // T1: [C], T2: [B], B1: [], B2: [A], p=0
    ASSERT_EQ(arc.b2Size(), 1u);

    // Insert A again — A ∈ B2! → CASE 3
    // δ2 = max(1, |B1|/|B2|) = max(1, 0/1) = 1
    // p = max(0-1, 0) = 0  (can't go below 0)
    auto v2 = arc.onInsert("A");
    ASSERT_TRUE(v2.has_value());
    ASSERT_NEAR(arc.getP(), 0.0, 0.001);

    // A moved from B2 to T2
    ASSERT_EQ(arc.b2Size(), 0u);
}

// =============================================================================
// Test: p adaptation — B1 hit increases p
// =============================================================================
TEST(TestPAdaptation) {
    ARCPolicy<std::string> arc(3);

    // Fill cache
    arc.onInsert("A");
    arc.onInsert("B");
    arc.onInsert("C");
    // T1: [C, B, A], p=0

    // Promote A to T2 so |T1| < c (needed for REPLACE to create ghosts)
    arc.onAccess("A");
    // T1: [C, B], T2: [A], p=0

    // Insert D: |T1|+|B1|=2 < c=3, total_t=3>=c → REPLACE(false)
    // |T1|=2 > p=0 → evict LRU of T1 = B → ghost to B1
    arc.onInsert("D");
    // T1: [D, C], T2: [A], B1: [B], p=0
    ASSERT_EQ(arc.b1Size(), 1u);
    ASSERT_NEAR(arc.getP(), 0.0, 0.001);

    // Insert E: |T1|+|B1|=2+1=3 == c=3 → Sub-case 4A
    // |T1|=2 < c=3 → discard oldest B1 ghost (B), REPLACE
    // REPLACE: |T1|=2 > p=0 → evict LRU of T1 = C → ghost C to B1
    arc.onInsert("E");
    // T1: [E, D], T2: [A], B1: [C], p=0  (B was discarded from B1)
    ASSERT_EQ(arc.b1Size(), 1u);  // C is the ghost now

    // Now hit C in B1 → CASE 2
    // δ1 = max(1, |B2|/|B1|) = max(1, 0/1) = 1
    // p = min(0+1, 3) = 1
    arc.onInsert("C");
    ASSERT_NEAR(arc.getP(), 1.0, 0.001);
}

// =============================================================================
// Test: Capacity of 1
// =============================================================================
TEST(TestCapacityOne) {
    ARCPolicy<std::string> arc(1);

    auto v1 = arc.onInsert("A");
    ASSERT_FALSE(v1.has_value());
    ASSERT_EQ(arc.size(), 1u);

    // Insert B — evicts A
    auto v2 = arc.onInsert("B");
    ASSERT_TRUE(v2.has_value());
    ASSERT_EQ(v2.value(), std::string("A"));
    ASSERT_EQ(arc.size(), 1u);
}

// =============================================================================
// Test: Remove from T1
// =============================================================================
TEST(TestRemoveFromT1) {
    ARCPolicy<std::string> arc(3);
    arc.onInsert("A");
    arc.onInsert("B");
    arc.onInsert("C");

    arc.remove("B");
    ASSERT_EQ(arc.size(), 2u);
    ASSERT_EQ(arc.t1Size(), 2u);  // A and C remain in T1
}

// =============================================================================
// Test: Remove from T2
// =============================================================================
TEST(TestRemoveFromT2) {
    ARCPolicy<std::string> arc(3);
    arc.onInsert("A");
    arc.onInsert("B");

    arc.onAccess("A");  // A promoted to T2
    ASSERT_EQ(arc.t2Size(), 1u);

    arc.remove("A");
    ASSERT_EQ(arc.t2Size(), 0u);
    ASSERT_EQ(arc.size(), 1u);
}

// =============================================================================
// Test: Remove non-existent key (no-op)
// =============================================================================
TEST(TestRemoveNonExistent) {
    ARCPolicy<std::string> arc(3);
    arc.onInsert("A");
    arc.remove("Z");  // No-op
    ASSERT_EQ(arc.size(), 1u);
}

// =============================================================================
// Test: Access non-existent key (no-op)
// =============================================================================
TEST(TestAccessNonExistent) {
    ARCPolicy<std::string> arc(3);
    arc.onInsert("A");
    arc.onAccess("Z");  // No-op, shouldn't crash
    ASSERT_EQ(arc.size(), 1u);
}

// =============================================================================
// Test: Warm insert — no eviction, no ghost checks
// =============================================================================
TEST(TestWarmInsert) {
    ARCPolicy<std::string> arc(3);

    // Warm-insert 5 keys into capacity-3 policy — no eviction
    arc.onWarmInsert("A");
    arc.onWarmInsert("B");
    arc.onWarmInsert("C");
    arc.onWarmInsert("D");
    arc.onWarmInsert("E");

    ASSERT_EQ(arc.size(), 5u);
    ASSERT_EQ(arc.t1Size(), 5u);  // All in T1
    ASSERT_EQ(arc.t2Size(), 0u);
}

// =============================================================================
// Test: Export keys from both T1 and T2
// =============================================================================
TEST(TestExportKeys) {
    ARCPolicy<std::string> arc(5);
    arc.onInsert("A");
    arc.onInsert("B");
    arc.onInsert("C");

    arc.onAccess("A");  // A → T2

    auto keys = arc.exportKeys();
    ASSERT_EQ(keys.size(), 3u);

    // All keys present (order depends on T1 then T2 iteration)
    std::sort(keys.begin(), keys.end());
    ASSERT_EQ(keys[0], std::string("A"));
    ASSERT_EQ(keys[1], std::string("B"));
    ASSERT_EQ(keys[2], std::string("C"));
}

// =============================================================================
// Test: Clone
// =============================================================================
TEST(TestClone) {
    ARCPolicy<std::string> arc(5);
    arc.onInsert("A");

    auto cloned = arc.clone(10);
    ASSERT_EQ(cloned->name(), std::string("ARC"));
    ASSERT_EQ(cloned->size(), 0u);
    ASSERT_EQ(cloned->capacity(), 10u);
}

// =============================================================================
// Test: Memory overhead is non-zero and grows
// =============================================================================
TEST(TestMemoryOverhead) {
    ARCPolicy<std::string> arc(100);
    size_t empty_overhead = arc.memoryOverhead();
    ASSERT_TRUE(empty_overhead > 0);

    arc.onInsert("A");
    arc.onInsert("B");
    arc.onInsert("C");
    size_t loaded_overhead = arc.memoryOverhead();
    ASSERT_TRUE(loaded_overhead > empty_overhead);
}

// =============================================================================
// Test: Integer keys
// =============================================================================
TEST(TestIntegerKeys) {
    ARCPolicy<int> arc(3);
    arc.onInsert(10);
    arc.onInsert(20);
    arc.onInsert(30);

    arc.onAccess(10);  // 10 → T2

    // Insert 40 — evicts from T1 (p=0, |T1|=2 > p=0)
    auto victim = arc.onInsert(40);
    ASSERT_TRUE(victim.has_value());
    // LRU of T1 is 20 (30 was inserted after 20, so 20 is older)
    ASSERT_EQ(victim.value(), 20);
}

// =============================================================================
// Test: Evict all and refill
// =============================================================================
TEST(TestEvictAllAndRefill) {
    ARCPolicy<std::string> arc(2);
    arc.onInsert("A");
    arc.onInsert("B");

    arc.remove("A");
    arc.remove("B");
    ASSERT_EQ(arc.size(), 0u);

    auto v1 = arc.onInsert("C");
    ASSERT_FALSE(v1.has_value());
    auto v2 = arc.onInsert("D");
    ASSERT_FALSE(v2.has_value());
    ASSERT_EQ(arc.size(), 2u);
}

// =============================================================================
// Test: Ghost list size is bounded by constraints
// =============================================================================
TEST(TestGhostListBounded) {
    ARCPolicy<std::string> arc(2);

    // When |T1| == c, sub-case 4A's else path evicts directly without ghosting.
    // So with only T1 items and no T2, no ghosts are created.
    arc.onInsert("A");
    arc.onInsert("B");
    // T1: [B, A], |T1|==c==2

    // Insert C: sub-case 4A, |T1| not < c → evict LRU of T1 directly (no ghost)
    auto v1 = arc.onInsert("C");
    ASSERT_EQ(v1.value(), std::string("A"));
    ASSERT_EQ(arc.b1Size(), 0u);  // No ghost — direct eviction

    // Insert D: same path
    auto v2 = arc.onInsert("D");
    ASSERT_EQ(v2.value(), std::string("B"));
    ASSERT_EQ(arc.b1Size(), 0u);  // Still no ghosts

    // Now create a scenario WITH ghosts: promote one item to T2 first
    arc.onAccess("C");  // C: T1→T2. T1: [D], T2: [C]
    // Insert E: |T1|+|B1|=1+0=1 < c=2, total_t=2>=c → REPLACE(false)
    // |T1|=1 > p=0 → evict LRU of T1 = D → ghost to B1
    auto v3 = arc.onInsert("E");
    ASSERT_EQ(v3.value(), std::string("D"));
    ASSERT_EQ(arc.b1Size(), 1u);  // NOW we have a ghost

    // Verify total is bounded: |T1|+|T2|+|B1|+|B2| <= 2c
    size_t total = arc.t1Size() + arc.t2Size() + arc.b1Size() + arc.b2Size();
    ASSERT_TRUE(total <= 2 * arc.capacity());
}

// =============================================================================
// Test: REPLACE evicts from T2 when T1 is within target
// =============================================================================
TEST(TestReplaceEvictsFromT2) {
    ARCPolicy<std::string> arc(3);

    // Build state where T2 has entries and T1 is within p
    arc.onInsert("A");
    arc.onInsert("B");
    arc.onInsert("C");
    // T1: [C, B, A], p=0

    // Promote all to T2
    arc.onAccess("A");  // T1: [C, B], T2: [A]
    arc.onAccess("B");  // T1: [C], T2: [B, A]
    arc.onAccess("C");  // T1: [], T2: [C, B, A]

    // Now |T1|=0 <= p=0. Insert D → Case 4
    // |T1|+|B1|=0 < c=3 → Sub-case 4B
    // total_all = 0+3+0+0 = 3 >= c=3
    // total_t = 0+3 = 3 >= c=3 → REPLACE(false)
    // |T1|=0 is NOT > p=0 → evict from T2
    auto v1 = arc.onInsert("D");
    ASSERT_TRUE(v1.has_value());
    ASSERT_EQ(v1.value(), std::string("A"));  // A is LRU of T2

    // D goes to T1
    ASSERT_EQ(arc.t1Size(), 1u);  // T1: [D]
    ASSERT_EQ(arc.t2Size(), 2u);  // T2: [C, B]
    ASSERT_EQ(arc.b2Size(), 1u);  // B2: [A] (ghosted from T2)
}

// =============================================================================
// Test: Large-scale — sequential scan into cache
// =============================================================================
TEST(TestLargeScaleSequential) {
    const size_t CAPACITY = 100;
    ARCPolicy<int> arc(CAPACITY);

    // Insert 200 unique keys sequentially
    for (int i = 0; i < 200; ++i) {
        arc.onInsert(i);
    }

    // Cache should have exactly CAPACITY entries
    ASSERT_EQ(arc.size(), CAPACITY);
}

// =============================================================================
// Test: Mixed workload — some frequently accessed, some one-shot
// =============================================================================
TEST(TestMixedWorkload) {
    ARCPolicy<std::string> arc(4);

    // Phase 1: Insert and create "hot" items
    arc.onInsert("hot1");
    arc.onInsert("hot2");
    arc.onInsert("cold1");
    arc.onInsert("cold2");

    // Promote hot items to T2
    arc.onAccess("hot1");
    arc.onAccess("hot2");

    // Phase 2: Scan with cold items — should evict cold items, not hot ones
    auto v1 = arc.onInsert("scan1");  // Should evict from T1 (cold items)
    ASSERT_TRUE(v1.has_value());

    auto v2 = arc.onInsert("scan2");
    ASSERT_TRUE(v2.has_value());

    // Hot items should survive in T2
    ASSERT_EQ(arc.t2Size(), 2u);  // hot1 and hot2 still in T2

    ASSERT_EQ(arc.size(), 4u);
}

// =============================================================================
// Test: Ghost directory cleanup (B2 trimmed when total = 2c)
// =============================================================================
TEST(TestDirectoryCleanup) {
    ARCPolicy<int> arc(2);

    // Fill cache with items, promote to T2, evict to create B2 ghosts
    arc.onInsert(1);    // T1: [1]
    arc.onInsert(2);    // T1: [2, 1]
    arc.onAccess(1);    // T2: [1], T1: [2]
    arc.onAccess(2);    // T2: [2, 1], T1: []

    // Insert 3 → evicts 1 from T2 to B2 (since T1 empty)
    arc.onInsert(3);
    // T1: [3], T2: [2], B2: [1]

    // Insert 4 → evicts from T1 or T2
    arc.onInsert(4);

    // The total should remain bounded by 2*c = 4
    size_t total = arc.t1Size() + arc.t2Size() + arc.b1Size() + arc.b2Size();
    ASSERT_TRUE(total <= 2 * arc.capacity());
}

// =============================================================================
// Main
// =============================================================================
int main() {
    std::cout << "=== ARC Policy Test Suite ===" << std::endl;

    RUN_TEST(TestEmpty);
    RUN_TEST(TestInsertsGoToT1);
    RUN_TEST(TestAccessPromotesToT2);
    RUN_TEST(TestAccessRefreshesT2);
    RUN_TEST(TestEvictionCreatesGhost);
    RUN_TEST(TestVerificationTrace);
    RUN_TEST(TestB2GhostHitDecreasesP);
    RUN_TEST(TestPAdaptation);
    RUN_TEST(TestCapacityOne);
    RUN_TEST(TestRemoveFromT1);
    RUN_TEST(TestRemoveFromT2);
    RUN_TEST(TestRemoveNonExistent);
    RUN_TEST(TestAccessNonExistent);
    RUN_TEST(TestWarmInsert);
    RUN_TEST(TestExportKeys);
    RUN_TEST(TestClone);
    RUN_TEST(TestMemoryOverhead);
    RUN_TEST(TestIntegerKeys);
    RUN_TEST(TestEvictAllAndRefill);
    RUN_TEST(TestGhostListBounded);
    RUN_TEST(TestReplaceEvictsFromT2);
    RUN_TEST(TestLargeScaleSequential);
    RUN_TEST(TestMixedWorkload);
    RUN_TEST(TestDirectoryCleanup);

    std::cout << "\n=== All 24 tests PASSED ===" << std::endl;
    return 0;
}

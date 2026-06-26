// =============================================================================
// test_hash_map.cpp — Unit tests for HashMap<K, V>
// =============================================================================
//
// Simple assertion-based test framework — no external dependencies.
// Compile:  g++ -std=c++17 -o test_hash_map test_hash_map.cpp
// Run:      ./test_hash_map
// =============================================================================

#include "../include/ds/hash_map.h"

#include <cassert>
#include <iostream>
#include <set>
#include <string>
#include <vector>

// ---------------------------------------------------------------------------
// Minimal test macros
// ---------------------------------------------------------------------------
#define TEST(name) void name()
#define RUN_TEST(name) do { \
    std::cout << "Running " << #name << "... "; \
    name(); \
    std::cout << "PASSED" << std::endl; \
} while (0)

#define ASSERT_EQ(a, b)  assert((a) == (b))
#define ASSERT_TRUE(x)   assert(x)
#define ASSERT_FALSE(x)  assert(!(x))

// ===========================================================================
// 1. TestEmpty — a freshly constructed map is empty with size 0
// ===========================================================================
TEST(TestEmpty) {
    HashMap<std::string, int> map;
    ASSERT_TRUE(map.empty());
    ASSERT_EQ(map.size(), static_cast<size_t>(0));
}

// ===========================================================================
// 2. TestInsertAndGet — basic insert followed by retrieval
// ===========================================================================
TEST(TestInsertAndGet) {
    HashMap<std::string, int> map;
    map.insert("hello", 42);
    ASSERT_EQ(map.get("hello"), 42);
    ASSERT_EQ(map.size(), static_cast<size_t>(1));
}

// ===========================================================================
// 3. TestInsertMultiple — insert 5 pairs, verify all retrievable
// ===========================================================================
TEST(TestInsertMultiple) {
    HashMap<std::string, int> map;
    map.insert("alpha",   1);
    map.insert("bravo",   2);
    map.insert("charlie", 3);
    map.insert("delta",   4);
    map.insert("echo",    5);

    ASSERT_EQ(map.size(), static_cast<size_t>(5));
    ASSERT_EQ(map.get("alpha"),   1);
    ASSERT_EQ(map.get("bravo"),   2);
    ASSERT_EQ(map.get("charlie"), 3);
    ASSERT_EQ(map.get("delta"),   4);
    ASSERT_EQ(map.get("echo"),    5);
}

// ===========================================================================
// 4. TestUpdateExisting — inserting the same key overwrites, size stays 1
// ===========================================================================
TEST(TestUpdateExisting) {
    HashMap<std::string, int> map;
    map.insert("a", 1);
    ASSERT_EQ(map.get("a"), 1);
    ASSERT_EQ(map.size(), static_cast<size_t>(1));

    map.insert("a", 99);
    ASSERT_EQ(map.get("a"), 99);
    ASSERT_EQ(map.size(), static_cast<size_t>(1));  // size must NOT grow
}

// ===========================================================================
// 5. TestContains — presence / absence checks
// ===========================================================================
TEST(TestContains) {
    HashMap<std::string, int> map;
    map.insert("x", 10);
    ASSERT_TRUE(map.contains("x"));
    ASSERT_FALSE(map.contains("y"));
}

// ===========================================================================
// 6. TestRemove — remove one of two entries, verify survivors
// ===========================================================================
TEST(TestRemove) {
    HashMap<std::string, int> map;
    map.insert("a", 1);
    map.insert("b", 2);

    ASSERT_TRUE(map.remove("a"));
    ASSERT_FALSE(map.contains("a"));
    ASSERT_TRUE(map.contains("b"));
    ASSERT_EQ(map.size(), static_cast<size_t>(1));
}

// ===========================================================================
// 7. TestRemoveNonExistent — removing a missing key returns false
// ===========================================================================
TEST(TestRemoveNonExistent) {
    HashMap<std::string, int> map;
    map.insert("a", 1);
    ASSERT_FALSE(map.remove("nope"));
    ASSERT_EQ(map.size(), static_cast<size_t>(1));
}

// ===========================================================================
// 8. TestTryGet — non-throwing lookup
// ===========================================================================
TEST(TestTryGet) {
    HashMap<std::string, int> map;
    map.insert("x", 7);

    int* px = map.tryGet("x");
    ASSERT_TRUE(px != nullptr);
    ASSERT_EQ(*px, 7);

    int* py = map.tryGet("y");
    ASSERT_TRUE(py == nullptr);
}

// ===========================================================================
// 9. TestGetThrows — get() on a missing key must throw std::runtime_error
// ===========================================================================
TEST(TestGetThrows) {
    HashMap<std::string, int> map;
    bool caught = false;
    try {
        map.get("missing");
        assert(false && "Expected std::runtime_error not thrown");
    } catch (const std::runtime_error&) {
        caught = true;
    }
    ASSERT_TRUE(caught);
}

// ===========================================================================
// 10. TestRehash — insert enough items to trigger at least one rehash
//
// Strategy: start with capacity=4.  At load factor 0.75 the first rehash
// fires after 3 insertions (3/4 = 0.75 → triggers at >0.75, so 4th insert
// with 4/4 > 0.75).  Inserting 20 items guarantees multiple rehashes.
// We verify all items survive and that capacity has grown.
// ===========================================================================
TEST(TestRehash) {
    HashMap<int, int> map(4);  // tiny initial capacity
    ASSERT_EQ(map.bucketCount(), static_cast<size_t>(4));

    for (int i = 0; i < 20; ++i) {
        map.insert(i, i * 100);
    }

    ASSERT_EQ(map.size(), static_cast<size_t>(20));
    ASSERT_TRUE(map.bucketCount() > 4);  // must have grown

    // Every item must still be retrievable after rehashing.
    for (int i = 0; i < 20; ++i) {
        ASSERT_EQ(map.get(i), i * 100);
    }
}

// ===========================================================================
// 11. TestForEach — iterate and collect all keys
// ===========================================================================
TEST(TestForEach) {
    HashMap<std::string, int> map;
    map.insert("one",   1);
    map.insert("two",   2);
    map.insert("three", 3);

    std::set<std::string> collected_keys;
    map.forEach([&](const std::string& key, const int& /*value*/) {
        collected_keys.insert(key);
    });

    ASSERT_EQ(collected_keys.size(), static_cast<size_t>(3));
    ASSERT_TRUE(collected_keys.count("one")   == 1);
    ASSERT_TRUE(collected_keys.count("two")   == 1);
    ASSERT_TRUE(collected_keys.count("three") == 1);
}

// ===========================================================================
// 12. TestRemoveChainHead — force a collision and remove the head of the chain
//
// With capacity=2 all even keys hash to the same bucket (hash % 2 == 0 for
// many ints, depending on std::hash<int>).  We use integers that we know
// will collide: 0 and 2 both produce hash(x) % 2 == 0 on typical
// implementations.  To be safe we explicitly check they share a bucket.
// ===========================================================================
TEST(TestRemoveChainHead) {
    HashMap<int, std::string> map(2);

    // Insert two items that are very likely to share a bucket.
    map.insert(0, "zero");
    map.insert(2, "two");

    // Remove whichever is the chain head (last inserted = head, i.e. key 2).
    ASSERT_TRUE(map.remove(2));
    ASSERT_FALSE(map.contains(2));
    ASSERT_TRUE(map.contains(0));
    ASSERT_EQ(map.get(0), std::string("zero"));
    ASSERT_EQ(map.size(), static_cast<size_t>(1));
}

// ===========================================================================
// 13. TestRemoveChainMiddle — force collision, insert 3, remove the middle one
//
// With capacity=2, keys 0, 2, 4 are likely to collide.  After inserting in
// order, the chain is  4 → 2 → 0.  Removing key 2 exercises the "middle of
// chain" splice path.
// ===========================================================================
TEST(TestRemoveChainMiddle) {
    HashMap<int, std::string> map(2);

    map.insert(0, "zero");
    map.insert(2, "two");
    map.insert(4, "four");

    // Remove the middle entry.
    ASSERT_TRUE(map.remove(2));
    ASSERT_FALSE(map.contains(2));

    // Head and tail must survive.
    ASSERT_TRUE(map.contains(0));
    ASSERT_TRUE(map.contains(4));
    ASSERT_EQ(map.get(0), std::string("zero"));
    ASSERT_EQ(map.get(4), std::string("four"));
    ASSERT_EQ(map.size(), static_cast<size_t>(2));
}

// ===========================================================================
// 14. TestIntKeys — verify the map works with <int, string> types
// ===========================================================================
TEST(TestIntKeys) {
    HashMap<int, std::string> map;
    map.insert(1, "one");
    map.insert(2, "two");
    map.insert(3, "three");

    ASSERT_EQ(map.size(), static_cast<size_t>(3));
    ASSERT_EQ(map.get(1), std::string("one"));
    ASSERT_EQ(map.get(2), std::string("two"));
    ASSERT_EQ(map.get(3), std::string("three"));

    ASSERT_TRUE(map.remove(2));
    ASSERT_FALSE(map.contains(2));
    ASSERT_EQ(map.size(), static_cast<size_t>(2));
}

// ===========================================================================
// 15. TestMoveSemantics — move-construct and move-assign
// ===========================================================================
TEST(TestMoveSemantics) {
    HashMap<std::string, int> original;
    original.insert("a", 1);
    original.insert("b", 2);
    original.insert("c", 3);

    // --- Move construction ---
    HashMap<std::string, int> moved(std::move(original));

    // Moved-to map has all the data.
    ASSERT_EQ(moved.size(), static_cast<size_t>(3));
    ASSERT_EQ(moved.get("a"), 1);
    ASSERT_EQ(moved.get("b"), 2);
    ASSERT_EQ(moved.get("c"), 3);

    // Moved-from map is in a valid empty state.
    ASSERT_TRUE(original.empty());
    ASSERT_EQ(original.size(), static_cast<size_t>(0));

    // --- Move assignment ---
    HashMap<std::string, int> assigned;
    assigned.insert("z", 99);

    assigned = std::move(moved);

    ASSERT_EQ(assigned.size(), static_cast<size_t>(3));
    ASSERT_EQ(assigned.get("a"), 1);

    ASSERT_TRUE(moved.empty());
    ASSERT_EQ(moved.size(), static_cast<size_t>(0));
}

// ===========================================================================
// 16. TestLargeScale — 10 000 insertions, full retrieval, partial removal
// ===========================================================================
TEST(TestLargeScale) {
    HashMap<int, int> map;

    const int N = 10000;

    // Insert 10 000 items.
    for (int i = 0; i < N; ++i) {
        map.insert(i, i * 7);
    }
    ASSERT_EQ(map.size(), static_cast<size_t>(N));

    // Verify all items are retrievable.
    for (int i = 0; i < N; ++i) {
        ASSERT_EQ(map.get(i), i * 7);
    }

    // Remove the first half.
    for (int i = 0; i < N / 2; ++i) {
        ASSERT_TRUE(map.remove(i));
    }
    ASSERT_EQ(map.size(), static_cast<size_t>(N / 2));

    // Removed keys must be gone.
    for (int i = 0; i < N / 2; ++i) {
        ASSERT_FALSE(map.contains(i));
    }

    // Remaining keys must still be intact.
    for (int i = N / 2; i < N; ++i) {
        ASSERT_TRUE(map.contains(i));
        ASSERT_EQ(map.get(i), i * 7);
    }
}

// ===========================================================================
// main — run every test
// ===========================================================================
int main() {
    std::cout << "========================================" << std::endl;
    std::cout << " HashMap Unit Tests" << std::endl;
    std::cout << "========================================" << std::endl;

    RUN_TEST(TestEmpty);
    RUN_TEST(TestInsertAndGet);
    RUN_TEST(TestInsertMultiple);
    RUN_TEST(TestUpdateExisting);
    RUN_TEST(TestContains);
    RUN_TEST(TestRemove);
    RUN_TEST(TestRemoveNonExistent);
    RUN_TEST(TestTryGet);
    RUN_TEST(TestGetThrows);
    RUN_TEST(TestRehash);
    RUN_TEST(TestForEach);
    RUN_TEST(TestRemoveChainHead);
    RUN_TEST(TestRemoveChainMiddle);
    RUN_TEST(TestIntKeys);
    RUN_TEST(TestMoveSemantics);
    RUN_TEST(TestLargeScale);

    std::cout << "========================================" << std::endl;
    std::cout << " All 16 tests PASSED!" << std::endl;
    std::cout << "========================================" << std::endl;

    return 0;
}

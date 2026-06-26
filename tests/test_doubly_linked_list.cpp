/// @file test_doubly_linked_list.cpp
/// @brief Unit tests for DoublyLinkedList — the foundational data structure
///        for the in-memory cache system (LRU / LFU / ARC).
///
/// Build & run (MSVC):
///   cl /EHsc /std:c++17 /I../include tests/test_doubly_linked_list.cpp /Fe:test_dll.exe && test_dll.exe
///
/// Build & run (g++ / clang++):
///   g++ -std=c++17 -I../include tests/test_doubly_linked_list.cpp -o test_dll && ./test_dll

#include "../include/ds/doubly_linked_list.h"

#include <cassert>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

// ---------------------------------------------------------------------------
// Minimal test framework — no external dependencies
// ---------------------------------------------------------------------------
#define TEST(name) void name()
#define RUN_TEST(name)                                                         \
    do {                                                                       \
        std::cout << "Running " << #name << "... ";                            \
        name();                                                                \
        std::cout << "PASSED" << std::endl;                                    \
    } while (0)
#define ASSERT_EQ(a, b) assert((a) == (b))
#define ASSERT_TRUE(x) assert(x)
#define ASSERT_FALSE(x) assert(!(x))

// ===========================================================================
// Test cases
// ===========================================================================

// 1. A freshly constructed list is empty with size 0.
TEST(TestEmpty) {
    DoublyLinkedList<int> list;
    ASSERT_TRUE(list.empty());
    ASSERT_EQ(list.size(), static_cast<size_t>(0));
    // begin() should equal end() (both point to / through the tail sentinel).
    ASSERT_EQ(list.begin(), list.end());
}

// 2. Push a single element to the front; front and back should be the same node.
TEST(TestPushFrontSingle) {
    DoublyLinkedList<int> list;
    DLLNode<int>* node = list.pushFront(42);

    ASSERT_FALSE(list.empty());
    ASSERT_EQ(list.size(), static_cast<size_t>(1));
    ASSERT_EQ(node->data, 42);
    ASSERT_EQ(list.front(), node);
    ASSERT_EQ(list.back(), node);
}

// 3. Push A, B, C to front → order is C, B, A (front to back).
TEST(TestPushFrontMultiple) {
    DoublyLinkedList<std::string> list;
    DLLNode<std::string>* a = list.pushFront("A");
    DLLNode<std::string>* b = list.pushFront("B");
    DLLNode<std::string>* c = list.pushFront("C");

    ASSERT_EQ(list.size(), static_cast<size_t>(3));
    ASSERT_EQ(list.front(), c);            // C is at the front (most recent push)
    ASSERT_EQ(list.back(), a);             // A is at the back (first push)
    ASSERT_EQ(list.front()->data, std::string("C"));
    ASSERT_EQ(list.back()->data, std::string("A"));

    // Verify internal linkage: C ⟷ B ⟷ A
    ASSERT_EQ(c->next, b);
    ASSERT_EQ(b->next, a);
    ASSERT_EQ(a->prev, b);
    ASSERT_EQ(b->prev, c);
}

// 4. Push a single element at the back.
TEST(TestPushBackSingle) {
    DoublyLinkedList<int> list;
    DLLNode<int>* node = list.pushBack(99);

    ASSERT_FALSE(list.empty());
    ASSERT_EQ(list.size(), static_cast<size_t>(1));
    ASSERT_EQ(node->data, 99);
    ASSERT_EQ(list.front(), node);
    ASSERT_EQ(list.back(), node);
}

// 5. Push A, B, C at back → order is A, B, C (front to back).
TEST(TestPushBackMultiple) {
    DoublyLinkedList<std::string> list;
    DLLNode<std::string>* a = list.pushBack("A");
    DLLNode<std::string>* b = list.pushBack("B");
    DLLNode<std::string>* c = list.pushBack("C");

    ASSERT_EQ(list.size(), static_cast<size_t>(3));
    ASSERT_EQ(list.front(), a);
    ASSERT_EQ(list.back(), c);
    ASSERT_EQ(list.front()->data, std::string("A"));
    ASSERT_EQ(list.back()->data, std::string("C"));

    // Linkage: A ⟷ B ⟷ C
    ASSERT_EQ(a->next, b);
    ASSERT_EQ(b->next, c);
    ASSERT_EQ(c->prev, b);
    ASSERT_EQ(b->prev, a);
}

// 6. pushFront A, B, C → order C, B, A; popFront returns C (MRU).
TEST(TestPopFront) {
    DoublyLinkedList<std::string> list;
    list.pushFront("A");
    list.pushFront("B");
    list.pushFront("C");

    std::string val = list.popFront();
    ASSERT_EQ(val, std::string("C"));
    ASSERT_EQ(list.size(), static_cast<size_t>(2));
    ASSERT_EQ(list.front()->data, std::string("B"));
    ASSERT_EQ(list.back()->data, std::string("A"));
}

// 7. pushFront A, B, C → order C, B, A; popBack returns A (LRU).
TEST(TestPopBack) {
    DoublyLinkedList<std::string> list;
    list.pushFront("A");
    list.pushFront("B");
    list.pushFront("C");

    std::string val = list.popBack();
    ASSERT_EQ(val, std::string("A"));
    ASSERT_EQ(list.size(), static_cast<size_t>(2));
    ASSERT_EQ(list.front()->data, std::string("C"));
    ASSERT_EQ(list.back()->data, std::string("B"));
}

// 8. Remove a middle node: push A, B, C (order C, B, A); remove B → C ⟷ A.
TEST(TestRemoveMiddle) {
    DoublyLinkedList<int> list;
    DLLNode<int>* a = list.pushFront(1);  // back
    DLLNode<int>* b = list.pushFront(2);  // middle
    DLLNode<int>* c = list.pushFront(3);  // front

    list.remove(b); // remove the middle node

    ASSERT_EQ(list.size(), static_cast<size_t>(2));
    ASSERT_EQ(list.front(), c);
    ASSERT_EQ(list.back(), a);
    // Verify C and A are directly linked.
    ASSERT_EQ(c->next, a);
    ASSERT_EQ(a->prev, c);
}

// 9. Remove the head-side node: push A, B (order B, A); remove B → only A.
TEST(TestRemoveHead) {
    DoublyLinkedList<int> list;
    DLLNode<int>* a = list.pushFront(1);  // back
    DLLNode<int>* b = list.pushFront(2);  // front

    list.remove(b); // remove front node

    ASSERT_EQ(list.size(), static_cast<size_t>(1));
    ASSERT_EQ(list.front(), a);
    ASSERT_EQ(list.back(), a);
    ASSERT_EQ(list.front()->data, 1);
}

// 10. Remove the tail-side node: push A, B (order B, A); remove A → only B.
TEST(TestRemoveTail) {
    DoublyLinkedList<int> list;
    DLLNode<int>* a = list.pushFront(1);  // back (tail side)
    DLLNode<int>* b = list.pushFront(2);  // front

    list.remove(a); // remove tail-side node

    ASSERT_EQ(list.size(), static_cast<size_t>(1));
    ASSERT_EQ(list.front(), b);
    ASSERT_EQ(list.back(), b);
    ASSERT_EQ(list.front()->data, 2);
}

// 11. moveToFront: push A, B, C at front → order C, B, A.
//     moveToFront(A) → order A, C, B.
TEST(TestMoveToFront) {
    DoublyLinkedList<std::string> list;
    DLLNode<std::string>* a = list.pushFront("A"); // will be at back
    DLLNode<std::string>* b = list.pushFront("B");
    DLLNode<std::string>* c = list.pushFront("C"); // currently at front

    // Before: C ⟷ B ⟷ A
    list.moveToFront(a);
    // After:  A ⟷ C ⟷ B

    ASSERT_EQ(list.size(), static_cast<size_t>(3));
    ASSERT_EQ(list.front(), a);
    ASSERT_EQ(list.front()->data, std::string("A"));
    ASSERT_EQ(a->next, c);
    ASSERT_EQ(c->next, b);
    ASSERT_EQ(list.back(), b);
}

// 12. moveToFront when already at front is a no-op.
TEST(TestMoveToFrontAlreadyAtFront) {
    DoublyLinkedList<int> list;
    DLLNode<int>* a = list.pushFront(1);
    DLLNode<int>* b = list.pushFront(2);

    // b is already at front.
    list.moveToFront(b);

    ASSERT_EQ(list.size(), static_cast<size_t>(2));
    ASSERT_EQ(list.front(), b);
    ASSERT_EQ(list.back(), a);
    ASSERT_EQ(b->next, a);
    ASSERT_EQ(a->prev, b);
}

// 13. moveToBack: push A, B, C at front → order C, B, A.
//     moveToBack(C) → order B, A, C.
TEST(TestMoveToBack) {
    DoublyLinkedList<std::string> list;
    DLLNode<std::string>* a = list.pushFront("A");
    DLLNode<std::string>* b = list.pushFront("B");
    DLLNode<std::string>* c = list.pushFront("C");

    // Before: C ⟷ B ⟷ A
    list.moveToBack(c);
    // After:  B ⟷ A ⟷ C

    ASSERT_EQ(list.size(), static_cast<size_t>(3));
    ASSERT_EQ(list.front(), b);
    ASSERT_EQ(list.back(), c);
    ASSERT_EQ(b->next, a);
    ASSERT_EQ(a->next, c);
    ASSERT_EQ(c->prev, a);
}

// 14. Single-element edge cases: moveToFront is a no-op, then popBack empties.
TEST(TestSingleElementOps) {
    DoublyLinkedList<int> list;
    DLLNode<int>* node = list.pushFront(7);

    // moveToFront on a single-element list should be a no-op.
    list.moveToFront(node);
    ASSERT_EQ(list.size(), static_cast<size_t>(1));
    ASSERT_EQ(list.front(), node);
    ASSERT_EQ(list.back(), node);

    // popBack should return the element and leave the list empty.
    int val = list.popBack();
    ASSERT_EQ(val, 7);
    ASSERT_TRUE(list.empty());
    ASSERT_EQ(list.size(), static_cast<size_t>(0));
}

// 15. Iteration: pushFront A, B, C → order C, B, A; iterate and collect.
TEST(TestIterationOrder) {
    DoublyLinkedList<std::string> list;
    list.pushFront("A");
    list.pushFront("B");
    list.pushFront("C");

    std::vector<std::string> collected;
    for (DLLNode<std::string>* n = list.begin(); n != list.end(); n = n->next) {
        collected.push_back(n->data);
    }

    ASSERT_EQ(collected.size(), static_cast<size_t>(3));
    ASSERT_EQ(collected[0], std::string("C"));
    ASSERT_EQ(collected[1], std::string("B"));
    ASSERT_EQ(collected[2], std::string("A"));
}

// 16. Move semantics: move-construct a new list from an existing one.
TEST(TestMoveSemantics) {
    DoublyLinkedList<int> list1;
    list1.pushFront(1);
    list1.pushFront(2);
    list1.pushFront(3);
    ASSERT_EQ(list1.size(), static_cast<size_t>(3));

    // Move-construct list2 from list1.
    DoublyLinkedList<int> list2(std::move(list1));

    // list2 should have all elements.
    ASSERT_EQ(list2.size(), static_cast<size_t>(3));
    ASSERT_EQ(list2.front()->data, 3);
    ASSERT_EQ(list2.back()->data, 1);

    // list1 should be in a valid empty state.
    ASSERT_TRUE(list1.empty());
    ASSERT_EQ(list1.size(), static_cast<size_t>(0));

    // Move-assign list1 from list2.
    list1 = std::move(list2);
    ASSERT_EQ(list1.size(), static_cast<size_t>(3));
    ASSERT_EQ(list1.front()->data, 3);
    ASSERT_TRUE(list2.empty());

    // Verify iteration still works on the moved-to list.
    std::vector<int> vals;
    for (auto* n = list1.begin(); n != list1.end(); n = n->next) {
        vals.push_back(n->data);
    }
    ASSERT_EQ(vals.size(), static_cast<size_t>(3));
    ASSERT_EQ(vals[0], 3);
    ASSERT_EQ(vals[1], 2);
    ASSERT_EQ(vals[2], 1);
}

// 17. Mixed operations: a realistic sequence of push/pop/move/remove.
TEST(TestMixedOps) {
    DoublyLinkedList<int> list;

    // Push 10, 20, 30 to front → order: 30, 20, 10
    DLLNode<int>* n10 = list.pushFront(10);
    list.pushFront(20);                     // n20 not referenced later (it gets evicted)
    DLLNode<int>* n30 = list.pushFront(30);
    ASSERT_EQ(list.size(), static_cast<size_t>(3));

    // Access n10 → moveToFront → order: 10, 30, 20
    list.moveToFront(n10);
    ASSERT_EQ(list.front()->data, 10);
    ASSERT_EQ(list.back()->data, 20);

    // Evict LRU (popBack) → removes 20 → order: 10, 30
    int evicted = list.popBack();
    ASSERT_EQ(evicted, 20);
    ASSERT_EQ(list.size(), static_cast<size_t>(2));

    // Push 40 to back → order: 10, 30, 40
    DLLNode<int>* n40 = list.pushBack(40);
    ASSERT_EQ(list.size(), static_cast<size_t>(3));
    ASSERT_EQ(list.back()->data, 40);

    // Remove n30 explicitly → order: 10, 40
    list.remove(n30);
    ASSERT_EQ(list.size(), static_cast<size_t>(2));
    ASSERT_EQ(list.front()->data, 10);
    ASSERT_EQ(list.back()->data, 40);

    // Move 40 to front → order: 40, 10
    list.moveToFront(n40);
    ASSERT_EQ(list.front()->data, 40);
    ASSERT_EQ(list.back()->data, 10);

    // Pop everything.
    ASSERT_EQ(list.popFront(), 40);
    ASSERT_EQ(list.popFront(), 10);
    ASSERT_TRUE(list.empty());

    // Popping from an empty list should throw.
    bool threw = false;
    try {
        list.popFront();
    } catch (const std::runtime_error&) {
        threw = true;
    }
    ASSERT_TRUE(threw);

    threw = false;
    try {
        list.popBack();
    } catch (const std::runtime_error&) {
        threw = true;
    }
    ASSERT_TRUE(threw);
}

// ===========================================================================
// main — run all tests
// ===========================================================================

int main() {
    std::cout << "=== DoublyLinkedList Test Suite ===" << std::endl;

    RUN_TEST(TestEmpty);
    RUN_TEST(TestPushFrontSingle);
    RUN_TEST(TestPushFrontMultiple);
    RUN_TEST(TestPushBackSingle);
    RUN_TEST(TestPushBackMultiple);
    RUN_TEST(TestPopFront);
    RUN_TEST(TestPopBack);
    RUN_TEST(TestRemoveMiddle);
    RUN_TEST(TestRemoveHead);
    RUN_TEST(TestRemoveTail);
    RUN_TEST(TestMoveToFront);
    RUN_TEST(TestMoveToFrontAlreadyAtFront);
    RUN_TEST(TestMoveToBack);
    RUN_TEST(TestSingleElementOps);
    RUN_TEST(TestIterationOrder);
    RUN_TEST(TestMoveSemantics);
    RUN_TEST(TestMixedOps);

    std::cout << "\n=== All tests PASSED ===" << std::endl;
    return 0;
}

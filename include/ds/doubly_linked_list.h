#pragma once

/// @file doubly_linked_list.h
/// @brief A header-only, template doubly linked list with sentinel nodes.
///
/// Design Overview
/// ===============
/// This list uses TWO sentinel (dummy) nodes — a head sentinel and a tail sentinel —
/// so that every real node always has valid prev and next pointers.  This eliminates
/// all null-pointer edge-case branches in insert/remove operations:
///
///     [HEAD sentinel] ⟷ [Node A] ⟷ [Node B] ⟷ … ⟷ [TAIL sentinel]
///
/// The sentinels are allocated in the constructor and freed in the destructor.
/// They never hold user data.
///
/// Intended Usage
/// ==============
/// This is the foundational data structure for an in-memory cache system that
/// supports LRU, LFU, and ARC eviction policies.  The key design contract is:
///
///   • pushFront / pushBack return a raw DLLNode<T>* pointer.
///   • The caller (e.g. an LRUCache) stores that pointer in a hash map.
///   • Later, the caller can hand the pointer back to remove() or moveToFront()
///     for O(1) operations — no searching required.
///
/// All mutating operations are O(1) in time and O(1) in auxiliary space.

#include <cstddef>   // size_t
#include <stdexcept> // std::runtime_error
#include <utility>   // std::move, std::exchange

// ---------------------------------------------------------------------------
// Node
// ---------------------------------------------------------------------------

/// @brief A node in the doubly linked list.
/// @tparam T  The type of data stored in the node.
template <typename T>
struct DLLNode {
    T data;              ///< The payload stored in this node.
    DLLNode<T>* prev;    ///< Pointer to the previous node (or head sentinel).
    DLLNode<T>* next;    ///< Pointer to the next node (or tail sentinel).

    /// Construct a node with a copy of @p val.
    explicit DLLNode(const T& val) : data(val), prev(nullptr), next(nullptr) {}

    /// Default constructor — used exclusively for sentinel nodes.
    /// The data member is value-initialised (T{}).
    DLLNode() : data(T{}), prev(nullptr), next(nullptr) {}
};

// ---------------------------------------------------------------------------
// DoublyLinkedList
// ---------------------------------------------------------------------------

/// @brief A doubly linked list with O(1) push/pop/remove/move operations.
/// @tparam T  The element type.
///
/// Copy construction and copy assignment are deleted to prevent accidental
/// double-free scenarios (multiple lists owning the same nodes).  Move
/// semantics are fully supported.
template <typename T>
class DoublyLinkedList {
private:
    DLLNode<T>* head_;   ///< Sentinel head — always present, never holds real data.
    DLLNode<T>* tail_;   ///< Sentinel tail — always present, never holds real data.
    size_t size_;         ///< Number of *real* (non-sentinel) nodes in the list.

    // ------------------------------------------------------------------
    // Private helpers
    // ------------------------------------------------------------------

    /// @brief Link a new node between two adjacent nodes.
    ///
    /// Before:  [prev] ⟷ [next]
    /// After:   [prev] ⟷ [node] ⟷ [next]
    ///
    /// @param node  The node to insert.
    /// @param prev  The node that will precede @p node.
    /// @param next  The node that will follow @p node.
    static void linkBetween(DLLNode<T>* node, DLLNode<T>* prev, DLLNode<T>* next) {
        node->prev = prev;
        node->next = next;
        prev->next = node;
        next->prev = node;
    }

    /// @brief Unlink a node from its neighbours WITHOUT deleting it.
    ///
    /// Before:  [A] ⟷ [node] ⟷ [B]
    /// After:   [A] ⟷ [B]            (node's own pointers are stale)
    ///
    /// @param node  The node to detach.  Must NOT be a sentinel.
    static void unlink(DLLNode<T>* node) {
        node->prev->next = node->next;
        node->next->prev = node->prev;
    }

    /// @brief Initialise an empty list by creating two linked sentinels.
    void initSentinels() {
        head_ = new DLLNode<T>();
        tail_ = new DLLNode<T>();
        head_->next = tail_;
        tail_->prev = head_;
        size_ = 0;
    }

public:
    // ------------------------------------------------------------------
    // Construction / Destruction
    // ------------------------------------------------------------------

    /// @brief Construct an empty list (two sentinels, zero real nodes).
    DoublyLinkedList() {
        initSentinels();
    }

    /// @brief Destroy the list — deletes every node including both sentinels.
    ///
    /// Walk from head_ through each ->next pointer, deleting as we go.
    /// After the loop, both head_ and tail_ are set to nullptr for safety.
    ~DoublyLinkedList() {
        DLLNode<T>* current = head_;
        while (current != nullptr) {
            DLLNode<T>* next = current->next;
            delete current;
            current = next;
        }
        head_ = nullptr;
        tail_ = nullptr;
    }

    // ------------------------------------------------------------------
    // Deleted copy semantics
    // ------------------------------------------------------------------

    /// Copying is deleted — two lists must never own the same nodes.
    DoublyLinkedList(const DoublyLinkedList&) = delete;
    DoublyLinkedList& operator=(const DoublyLinkedList&) = delete;

    // ------------------------------------------------------------------
    // Move semantics
    // ------------------------------------------------------------------

    /// @brief Move-construct from @p other.
    ///
    /// Steals the sentinel chain and size from @p other, then leaves @p other
    /// in a valid empty state (fresh sentinels, size 0).
    DoublyLinkedList(DoublyLinkedList&& other) noexcept
        : head_(other.head_), tail_(other.tail_), size_(other.size_) {
        // Put 'other' into a valid empty state so its destructor is safe.
        other.head_ = nullptr;
        other.tail_ = nullptr;
        other.size_ = 0;
        other.initSentinels();
    }

    /// @brief Move-assign from @p other.
    ///
    /// Destroys our current nodes, then steals from @p other.
    DoublyLinkedList& operator=(DoublyLinkedList&& other) noexcept {
        if (this != &other) {
            // 1. Free our own nodes (including sentinels).
            DLLNode<T>* current = head_;
            while (current != nullptr) {
                DLLNode<T>* next = current->next;
                delete current;
                current = next;
            }

            // 2. Steal other's state.
            head_ = other.head_;
            tail_ = other.tail_;
            size_ = other.size_;

            // 3. Leave other in a valid empty state.
            other.head_ = nullptr;
            other.tail_ = nullptr;
            other.size_ = 0;
            other.initSentinels();
        }
        return *this;
    }

    // ------------------------------------------------------------------
    // Core O(1) operations
    // ------------------------------------------------------------------

    /// @brief Insert a new node at the front (MRU position).
    ///
    /// Allocates a new DLLNode and links it between the head sentinel and
    /// whatever currently follows it.
    ///
    /// @param val  The value to store.
    /// @return     Pointer to the newly created node.  The caller typically
    ///             stores this in a hash map for O(1) lookup later.
    DLLNode<T>* pushFront(const T& val) {
        DLLNode<T>* node = new DLLNode<T>(val);
        linkBetween(node, head_, head_->next);
        ++size_;
        return node;
    }

    /// @brief Insert a new node at the back (LRU position).
    ///
    /// @param val  The value to store.
    /// @return     Pointer to the newly created node.
    DLLNode<T>* pushBack(const T& val) {
        DLLNode<T>* node = new DLLNode<T>(val);
        linkBetween(node, tail_->prev, tail_);
        ++size_;
        return node;
    }

    /// @brief Remove and return the data from the front node.
    ///
    /// @return The data held by the first real node.
    /// @throws std::runtime_error if the list is empty.
    T popFront() {
        if (empty()) {
            throw std::runtime_error("popFront() called on empty DoublyLinkedList");
        }
        DLLNode<T>* node = head_->next;
        T data = node->data;
        remove(node);
        return data;
    }

    /// @brief Remove and return the data from the back node (LRU eviction).
    ///
    /// In a cache context this is the eviction operation — the tail node is
    /// the least-recently-used entry.
    ///
    /// @return The data held by the last real node.
    /// @throws std::runtime_error if the list is empty.
    T popBack() {
        if (empty()) {
            throw std::runtime_error("popBack() called on empty DoublyLinkedList");
        }
        DLLNode<T>* node = tail_->prev;
        T data = node->data;
        remove(node);
        return data;
    }

    /// @brief Remove a specific node from the list and free its memory.
    ///
    /// The caller is responsible for ensuring that @p node is a real node
    /// (not a sentinel) and that it currently belongs to this list.
    ///
    /// Typical usage: the cache's hash map holds a pointer obtained from
    /// pushFront(); when an entry is evicted or explicitly deleted, the
    /// cache passes that pointer here.
    ///
    /// @param node  The node to remove.  Must not be a sentinel.
    void remove(DLLNode<T>* node) {
        unlink(node);
        delete node;
        --size_;
    }

    /// @brief Move an existing node to the front (MRU position).
    ///
    /// This is the performance-critical "access" operation for LRU caches.
    /// No memory allocation or deallocation occurs — only four pointer
    /// assignments (unlink + re-link).
    ///
    /// @param node  The node to promote.  Must not be a sentinel.
    void moveToFront(DLLNode<T>* node) {
        // Optimisation: if node is already at front, nothing to do.
        if (node->prev == head_) {
            return;
        }
        unlink(node);
        linkBetween(node, head_, head_->next);
    }

    /// @brief Move an existing node to the back (LRU position).
    ///
    /// @param node  The node to demote.  Must not be a sentinel.
    void moveToBack(DLLNode<T>* node) {
        // Optimisation: if node is already at back, nothing to do.
        if (node->next == tail_) {
            return;
        }
        unlink(node);
        linkBetween(node, tail_->prev, tail_);
    }

    // ------------------------------------------------------------------
    // Accessors
    // ------------------------------------------------------------------

    /// @brief Return the first real node (the one right after the head sentinel).
    /// @return Pointer to the front node, or the tail sentinel if empty.
    DLLNode<T>* front() const {
        return head_->next;
    }

    /// @brief Return the last real node (the one right before the tail sentinel).
    /// @return Pointer to the back node, or the head sentinel if empty.
    DLLNode<T>* back() const {
        return tail_->prev;
    }

    /// @brief Return the number of real (non-sentinel) nodes.
    size_t size() const {
        return size_;
    }

    /// @brief Check whether the list contains zero real nodes.
    bool empty() const {
        return size_ == 0;
    }

    // ------------------------------------------------------------------
    // Iteration support
    // ------------------------------------------------------------------

    /// @brief Return an iterator-like pointer to the first real node.
    ///
    /// Iterate forward:
    /// @code
    ///   for (auto* n = list.begin(); n != list.end(); n = n->next) { … }
    /// @endcode
    DLLNode<T>* begin() const {
        return head_->next;
    }

    /// @brief Return a past-the-end pointer (the tail sentinel).
    DLLNode<T>* end() const {
        return tail_;
    }
};

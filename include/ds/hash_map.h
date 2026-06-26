#pragma once

// =============================================================================
// HashMap — Open-addressing-free hash table with separate chaining
// =============================================================================
//
// Design
// ------
// Each bucket holds a singly linked list (chain) of HashEntry nodes whose keys
// hash to the same bucket index.  This gives O(1) amortised lookup/insert/remove
// as long as chains stay short, which we guarantee by rehashing when the load
// factor exceeds 0.75.
//
//   buckets_[0] → [Entry A] → [Entry D] → nullptr
//   buckets_[1] → nullptr
//   buckets_[2] → [Entry B] → nullptr
//   buckets_[3] → [Entry C] → [Entry E] → nullptr
//
// The class is used by cache eviction policies (LRU, LFU, ARC) for O(1) key
// lookups.  It is header-only because it is a template.
//
// Memory management
// -----------------
// • buckets_ is a raw array of pointers allocated with new[] / delete[].
// • Each HashEntry is individually allocated with new / delete.
// • Copy is deleted; move semantics are supported.
// • The destructor walks every chain and frees every node, then frees the
//   bucket array itself.
// =============================================================================

#include <cstddef>     // size_t
#include <functional>  // std::hash
#include <stdexcept>   // std::runtime_error
#include <utility>     // std::move, std::swap

// -----------------------------------------------------------------------------
// HashEntry — a single node in the chain
// -----------------------------------------------------------------------------
template<typename K, typename V>
struct HashEntry {
    K key;
    V value;
    HashEntry* next;  // Next node in the same bucket's chain (nullptr = end)

    HashEntry(const K& k, const V& v)
        : key(k), value(v), next(nullptr) {}
};

// -----------------------------------------------------------------------------
// HashMap
// -----------------------------------------------------------------------------
template<typename K, typename V>
class HashMap {
private:
    HashEntry<K,V>** buckets_;   // Array of chain-head pointers
    size_t size_;                // Total number of stored entries
    size_t capacity_;            // Number of buckets (length of buckets_ array)

    // Rehash when size_ / capacity_ exceeds this threshold.
    static constexpr double MAX_LOAD_FACTOR = 0.75;

    // -------------------------------------------------------------------------
    // hashIndex — map a key to a bucket index in [0, capacity_)
    // -------------------------------------------------------------------------
    size_t hashIndex(const K& key) const {
        return std::hash<K>{}(key) % capacity_;
    }

    // -------------------------------------------------------------------------
    // rehash — double the bucket count and redistribute every entry
    //
    // Algorithm:
    //   1. Allocate a new bucket array of twice the current capacity.
    //   2. Walk every chain in the old array.  For each node, compute its new
    //      index (hash % new_capacity) and prepend it to the corresponding
    //      chain in the new array.  The nodes themselves are *reused*, not
    //      copied or deleted.
    //   3. Free the old bucket array (just the pointer array — the entries have
    //      been moved to the new array).
    //   4. Update capacity_.
    // -------------------------------------------------------------------------
    void rehash() {
        size_t new_capacity = capacity_ * 2;
        HashEntry<K,V>** new_buckets = new HashEntry<K,V>*[new_capacity];

        // Initialise every new bucket to empty.
        for (size_t i = 0; i < new_capacity; ++i) {
            new_buckets[i] = nullptr;
        }

        // Redistribute existing entries into the new bucket array.
        for (size_t i = 0; i < capacity_; ++i) {
            HashEntry<K,V>* current = buckets_[i];
            while (current != nullptr) {
                // Save next pointer before we overwrite it.
                HashEntry<K,V>* next_entry = current->next;

                // Compute new bucket index with the enlarged capacity.
                size_t new_index = std::hash<K>{}(current->key) % new_capacity;

                // Prepend node to the new chain.
                current->next = new_buckets[new_index];
                new_buckets[new_index] = current;

                current = next_entry;
            }
        }

        // Free only the old pointer array — the nodes now live in new_buckets.
        delete[] buckets_;

        buckets_  = new_buckets;
        capacity_ = new_capacity;
    }

    // -------------------------------------------------------------------------
    // destroyAllEntries — free every HashEntry node across all chains
    //
    // Called by the destructor and by move-assignment (to release the target's
    // previous contents).
    // -------------------------------------------------------------------------
    void destroyAllEntries() {
        for (size_t i = 0; i < capacity_; ++i) {
            HashEntry<K,V>* current = buckets_[i];
            while (current != nullptr) {
                HashEntry<K,V>* to_delete = current;
                current = current->next;
                delete to_delete;
            }
        }
        delete[] buckets_;
    }

public:
    // =========================================================================
    // Construction / destruction
    // =========================================================================

    // -------------------------------------------------------------------------
    // Constructor — allocate the bucket array and zero-initialise it
    // -------------------------------------------------------------------------
    explicit HashMap(size_t initial_capacity = 16)
        : size_(0), capacity_(initial_capacity == 0 ? 1 : initial_capacity)
    {
        buckets_ = new HashEntry<K,V>*[capacity_];
        for (size_t i = 0; i < capacity_; ++i) {
            buckets_[i] = nullptr;
        }
    }

    // -------------------------------------------------------------------------
    // Destructor — walk every chain and free every node, then free the array
    // -------------------------------------------------------------------------
    ~HashMap() {
        destroyAllEntries();
    }

    // =========================================================================
    // Copy is deleted (non-copyable)
    // =========================================================================
    HashMap(const HashMap&) = delete;
    HashMap& operator=(const HashMap&) = delete;

    // =========================================================================
    // Move semantics
    // =========================================================================

    // -------------------------------------------------------------------------
    // Move constructor — steal the other map's guts, leave it in a valid but
    // empty state (with its own tiny bucket array so the destructor is safe).
    // -------------------------------------------------------------------------
    HashMap(HashMap&& other) noexcept
        : buckets_(other.buckets_),
          size_(other.size_),
          capacity_(other.capacity_)
    {
        // Put `other` into a well-defined empty state.
        other.capacity_ = 1;
        other.size_     = 0;
        other.buckets_  = new HashEntry<K,V>*[1];
        other.buckets_[0] = nullptr;
    }

    // -------------------------------------------------------------------------
    // Move assignment — release our current entries, then take ownership of
    // the other map's storage.
    // -------------------------------------------------------------------------
    HashMap& operator=(HashMap&& other) noexcept {
        if (this != &other) {
            // Release our current contents.
            destroyAllEntries();

            // Steal other's storage.
            buckets_  = other.buckets_;
            size_     = other.size_;
            capacity_ = other.capacity_;

            // Reset other to a valid empty state.
            other.capacity_ = 1;
            other.size_     = 0;
            other.buckets_  = new HashEntry<K,V>*[1];
            other.buckets_[0] = nullptr;
        }
        return *this;
    }

    // =========================================================================
    // Core operations — all O(1) amortised
    // =========================================================================

    // -------------------------------------------------------------------------
    // insert — add a new entry or update an existing one
    //
    // Algorithm:
    //   1. Hash the key to find the bucket index.
    //   2. Walk the chain looking for a matching key.
    //      • If found → overwrite the value (do NOT increment size_).
    //      • If not found → allocate a new node and prepend it to the chain.
    //   3. After a genuine insertion, check the load factor and rehash if it
    //      exceeds MAX_LOAD_FACTOR (0.75).
    // -------------------------------------------------------------------------
    void insert(const K& key, const V& value) {
        size_t index = hashIndex(key);

        // Search the chain for an existing entry with the same key.
        HashEntry<K,V>* current = buckets_[index];
        while (current != nullptr) {
            if (current->key == key) {
                // Key already exists — update in place.
                current->value = value;
                return;
            }
            current = current->next;
        }

        // Key not found — create a new node and prepend it to the chain.
        HashEntry<K,V>* new_entry = new HashEntry<K,V>(key, value);
        new_entry->next = buckets_[index];
        buckets_[index] = new_entry;
        ++size_;

        // Rehash if the load factor has been exceeded.
        if (static_cast<double>(size_) / static_cast<double>(capacity_) > MAX_LOAD_FACTOR) {
            rehash();
        }
    }

    // -------------------------------------------------------------------------
    // contains — check whether a key exists
    // -------------------------------------------------------------------------
    bool contains(const K& key) const {
        size_t index = hashIndex(key);
        HashEntry<K,V>* current = buckets_[index];
        while (current != nullptr) {
            if (current->key == key) {
                return true;
            }
            current = current->next;
        }
        return false;
    }

    // -------------------------------------------------------------------------
    // get — return a mutable reference to the value associated with `key`
    //
    // Throws std::runtime_error if the key is not present.
    // -------------------------------------------------------------------------
    V& get(const K& key) {
        size_t index = hashIndex(key);
        HashEntry<K,V>* current = buckets_[index];
        while (current != nullptr) {
            if (current->key == key) {
                return current->value;
            }
            current = current->next;
        }
        throw std::runtime_error("Key not found");
    }

    // -------------------------------------------------------------------------
    // get (const) — return a const reference to the value associated with `key`
    //
    // Throws std::runtime_error if the key is not present.
    // -------------------------------------------------------------------------
    const V& get(const K& key) const {
        size_t index = hashIndex(key);
        const HashEntry<K,V>* current = buckets_[index];
        while (current != nullptr) {
            if (current->key == key) {
                return current->value;
            }
            current = current->next;
        }
        throw std::runtime_error("Key not found");
    }

    // -------------------------------------------------------------------------
    // tryGet — return a pointer to the value, or nullptr if not found
    //
    // Preferred over get() when the caller can handle a missing key without
    // an exception.
    // -------------------------------------------------------------------------
    V* tryGet(const K& key) {
        size_t index = hashIndex(key);
        HashEntry<K,V>* current = buckets_[index];
        while (current != nullptr) {
            if (current->key == key) {
                return &(current->value);
            }
            current = current->next;
        }
        return nullptr;
    }

    // -------------------------------------------------------------------------
    // tryGet (const) — const overload
    // -------------------------------------------------------------------------
    const V* tryGet(const K& key) const {
        size_t index = hashIndex(key);
        const HashEntry<K,V>* current = buckets_[index];
        while (current != nullptr) {
            if (current->key == key) {
                return &(current->value);
            }
            current = current->next;
        }
        return nullptr;
    }

    // -------------------------------------------------------------------------
    // remove — delete the entry for `key` if it exists
    //
    // Algorithm:
    //   1. Hash the key to find the bucket.
    //   2. Walk the chain, keeping a pointer to the *previous* node so we can
    //      unlink the target.
    //      • If the target is the chain head → advance the bucket pointer.
    //      • Otherwise → splice it out by setting prev->next = target->next.
    //   3. Delete the node and decrement size_.
    //
    // Returns true if the key was found and removed, false otherwise.
    // -------------------------------------------------------------------------
    bool remove(const K& key) {
        size_t index = hashIndex(key);
        HashEntry<K,V>* current = buckets_[index];
        HashEntry<K,V>* prev    = nullptr;

        while (current != nullptr) {
            if (current->key == key) {
                if (prev == nullptr) {
                    // Target is the head of the chain.
                    buckets_[index] = current->next;
                } else {
                    // Target is in the middle or at the end.
                    prev->next = current->next;
                }
                delete current;
                --size_;
                return true;
            }
            prev    = current;
            current = current->next;
        }
        return false;
    }

    // =========================================================================
    // Observers
    // =========================================================================

    /// Number of stored key-value pairs.
    size_t size() const { return size_; }

    /// True when the map contains no entries.
    bool empty() const { return size_ == 0; }

    /// Current number of buckets (grows via rehash).
    size_t bucketCount() const { return capacity_; }

    // =========================================================================
    // Iteration
    // =========================================================================

    // -------------------------------------------------------------------------
    // forEach — invoke `fn(const K& key, const V& value)` for every entry
    //
    // Iteration order is unspecified (depends on hash distribution and
    // insertion order within each chain).  This is used by the cache layer to
    // export all keys during a hot-swap between eviction policies.
    // -------------------------------------------------------------------------
    template<typename Fn>
    void forEach(Fn fn) const {
        for (size_t i = 0; i < capacity_; ++i) {
            const HashEntry<K,V>* current = buckets_[i];
            while (current != nullptr) {
                fn(current->key, current->value);
                current = current->next;
            }
        }
    }
};
